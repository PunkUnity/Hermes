/**
 * @file tests/unit/test_adaptive_bitrate.cpp
 * @brief Choosing the encoder bitrate from client loss reports and the round trip.
 */
#include "../tests_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <src/adaptive_bitrate.h>
#include <src/adaptive_fec.h>
#include <src/video_loss_monitor.h>
#include <vector>

namespace {
  using stream::adaptive_bitrate_t;
  using stream::adaptive_fec_t;
  using stream::video_loss_monitor_t;
  using reason_e = adaptive_bitrate_t::reason_e;

  // ---------------------------------------------------------------------------
  // Direct drive: hand the controller counters by hand.
  // ---------------------------------------------------------------------------

  struct feed_t {
    adaptive_bitrate_t abr;
    adaptive_bitrate_t::sample_t sample;
    std::int64_t now_ms {0};
    int requested {50000};
    int floor {5000};

    bool started {false};

    /// One second at 60 fps, which is exactly one of the controller's windows: @p packets data
    /// packets a frame, @p missing of them lost in the second, @p dropped frames the client
    /// could not rebuild.
    int second(std::uint64_t packets_per_frame, std::uint64_t missing, std::uint64_t dropped, std::int64_t rtt_ms = -1) {
      if (!started) {
        started = true;
        sample.rtt_ms = rtt_ms;
        abr.update(sample, now_ms, requested, floor);
      }
      const auto start_ms = now_ms;
      int last = 0;
      for (int frame = 0; frame < 60; ++frame) {
        sample.sent_data += packets_per_frame;
        if (frame == 30) {
          sample.missing += missing;
          sample.dropped_frames += dropped;
          if (missing > 0 || dropped > 0) {
            sample.reported += 1;
          }
        }
        sample.rtt_ms = rtt_ms;
        now_ms = start_ms + (frame + 1) * 1000 / 60;
        last = abr.update(sample, now_ms, requested, floor);
      }
      return last;
    }
  };

  TEST(AdaptiveBitrate, StartsAtTheRequestedBitrate) {
    feed_t feed;
    EXPECT_EQ(feed.abr.update(feed.sample, 0, 50000, 5000), 50000);
  }

  TEST(AdaptiveBitrate, NoReportsAndNoRoundTripChangeNothing) {
    feed_t feed;
    for (int i = 0; i < 30; ++i) {
      EXPECT_EQ(feed.second(40, 0, 0), 50000);
    }
    EXPECT_EQ(feed.abr.cuts(), 0u);
  }

  TEST(AdaptiveBitrate, RepairedLossWithAFlatRoundTripIsLeftToFec) {
    feed_t feed;
    feed.sample.reported = 1;
    for (int i = 0; i < 30; ++i) {
      // 5% of the packets, every one of them repaired by parity.
      EXPECT_EQ(feed.second(40, 120, 0, 3), 50000);
    }
    EXPECT_EQ(feed.abr.cuts(), 0u);
  }

  TEST(AdaptiveBitrate, OnePacketOfAnEightPacketFrameDoesNotHalveTheBitrate) {
    // The Sunshine fork bug: 1 of 8 packets read as 12.5% loss. Here it is 1 of 480.
    feed_t feed;
    feed.requested = 4000;
    feed.floor = 1000;
    for (int i = 0; i < 30; ++i) {
      EXPECT_EQ(feed.second(8, 1, 0, 3), 4000);
    }
    EXPECT_EQ(feed.abr.cuts(), 0u);
  }

  TEST(AdaptiveBitrate, ASingleDroppedFrameDoesNotCut) {
    feed_t feed;
    feed.second(8, 0, 0, 3);
    feed.second(8, 8, 1, 3);
    feed.second(8, 0, 0, 3);
    feed.second(8, 8, 1, 3);
    EXPECT_EQ(feed.abr.target_kbps(), 50000);
  }

  TEST(AdaptiveBitrate, DroppedFramesCutByAQuarter) {
    feed_t feed;
    feed.second(40, 0, 0, 3);
    feed.second(40, 0, 0, 3);
    EXPECT_EQ(feed.second(40, 200, 3, 3), 37500);
    EXPECT_EQ(feed.abr.last_reason(), reason_e::unrecoverable);
  }

  TEST(AdaptiveBitrate, ReportsAboutTheOldRateAreFencedOff) {
    feed_t feed;
    feed.second(40, 0, 0, 3);
    feed.second(40, 200, 3, 3);
    ASSERT_EQ(feed.abr.target_kbps(), 37500);
    // Late reports about frames sent at 50 Mbps keep arriving for the next second.
    EXPECT_EQ(feed.second(40, 200, 3, 3), 37500);
    // Past the fence, loss that goes on is about the new rate and cuts again.
    EXPECT_EQ(feed.second(40, 200, 3, 3), 28125);
  }

  TEST(AdaptiveBitrate, HeavyLossCutsOnlyWhenItLasts) {
    feed_t feed;
    feed.second(40, 0, 0, 3);
    EXPECT_EQ(feed.second(40, 360, 0, 3), 50000);  // 15% for one second
    EXPECT_EQ(feed.second(40, 0, 0, 3), 50000);
    feed.second(40, 360, 0, 3);
    EXPECT_EQ(feed.second(40, 360, 0, 3), 37500);
    EXPECT_EQ(feed.abr.last_reason(), reason_e::heavy_loss);
  }

  TEST(AdaptiveBitrate, ParityAddedSinceTheLastChangeComesOutOfTheVideoShare) {
    feed_t feed;
    feed.sample.fec_percentage = 20;
    feed.second(40, 0, 0, 3);
    feed.sample.fec_percentage = 50;
    // 75% of the wire rate at 20% parity, now carrying 50%: 50000 * 0.75 * 120 / 150.
    EXPECT_EQ(feed.second(40, 200, 3, 3), 30000);
  }

  TEST(AdaptiveBitrate, OneCutNeverMoreThanHalves) {
    feed_t feed;
    feed.sample.fec_percentage = 1;
    feed.second(40, 0, 0, 3);
    feed.sample.fec_percentage = 200;
    EXPECT_EQ(feed.second(40, 200, 3, 3), 25000);
  }

  TEST(AdaptiveBitrate, AStandingQueueCutsButNotBelowHalf) {
    feed_t feed;
    feed.second(40, 0, 0, 5);
    // Two windows to cut, a fenced one, two more: three cuts take nine seconds. (The model
    // keeps the queue whatever the rate; on a real path the cuts drain it.)
    for (int i = 0; i < 12; ++i) {
      feed.second(40, 0, 0, 80);
    }
    EXPECT_EQ(feed.abr.target_kbps(), 25000);
    EXPECT_EQ(feed.abr.last_reason(), reason_e::queue);
  }

  TEST(AdaptiveBitrate, AQueueDuringAStillPictureIsNotThisStreams) {
    feed_t feed;
    feed.second(1, 0, 0, 5);
    for (int i = 0; i < 10; ++i) {
      EXPECT_EQ(feed.second(1, 0, 0, 80), 50000);
    }
  }

  TEST(AdaptiveBitrate, ClimbsBackAfterTheHold) {
    feed_t feed;
    feed.sample.reported = 1;
    feed.second(40, 0, 0, 3);
    feed.second(40, 200, 3, 3);
    ASSERT_EQ(feed.abr.target_kbps(), 37500);
    feed.second(40, 0, 0, 3);
    feed.second(40, 0, 0, 3);
    EXPECT_EQ(feed.abr.target_kbps(), 37500) << "held for three seconds after a cut";
    int seconds = 0;
    while (feed.abr.target_kbps() < 50000 && seconds < 120) {
      feed.second(40, 0, 0, 3);
      ++seconds;
    }
    EXPECT_EQ(feed.abr.target_kbps(), 50000);
    EXPECT_LE(seconds, 40);
  }

  TEST(AdaptiveBitrate, AStillPictureDoesNotClimb) {
    feed_t feed;
    feed.sample.reported = 1;
    feed.second(40, 0, 0, 3);
    feed.second(40, 200, 3, 3);
    for (int i = 0; i < 20; ++i) {
      feed.second(1, 0, 0, 3);
    }
    EXPECT_EQ(feed.abr.target_kbps(), 37500);
  }

  TEST(AdaptiveBitrate, NeverBelowTheFloor) {
    feed_t feed;
    feed.floor = 20000;
    for (int i = 0; i < 20; ++i) {
      feed.second(40, 400, 10, 3);
    }
    EXPECT_EQ(feed.abr.target_kbps(), 20000);
  }

  TEST(AdaptiveBitrate, ANewRequestedBitrateStartsOver) {
    feed_t feed;
    feed.second(40, 0, 0, 3);
    feed.second(40, 200, 3, 3);
    ASSERT_LT(feed.abr.target_kbps(), 50000);
    feed.requested = 20000;
    EXPECT_EQ(feed.second(40, 0, 0, 3), 20000);
  }

  TEST(AdaptiveBitrate, AStalledThreadIsNotEvidence) {
    feed_t feed;
    feed.second(40, 0, 0, 3);
    feed.sample.missing += 1000;
    feed.sample.dropped_frames += 20;
    feed.sample.reported += 1;
    feed.now_ms += 10000;
    feed.abr.update(feed.sample, feed.now_ms, feed.requested, feed.floor);
    EXPECT_EQ(feed.abr.target_kbps(), 50000);
  }

  // ---------------------------------------------------------------------------
  // Closed loop: the controller, adaptive FEC and the loss monitor against a modelled link.
  // ---------------------------------------------------------------------------

  /// splitmix64, so runs are bit-identical everywhere.
  struct rng_t {
    std::uint64_t state;

    std::uint64_t next() {
      std::uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
      z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
      z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
      return z ^ (z >> 31);
    }

    double uniform() {
      return static_cast<double>(next() >> 11) / static_cast<double>(1ULL << 53);
    }
  };

  /// What the link does at a given moment.
  struct link_state_t {
    int capacity_kbps {200000};
    double random_loss {0};
    /// Bottleneck buffer, in ms of capacity; packets that do not fit are dropped.
    int buffer_ms {50};
  };

  struct sim_result_t {
    std::vector<int> target_per_second;
    std::vector<std::int64_t> rtt_per_second;
    std::uint64_t dropped_frames {0};
    unsigned int cuts {0};
  };

  /**
   * Runs a session at 60 fps for @p seconds.
   *
   * Each frame is exactly the target bitrate's share, cut into 1 KiB data packets with
   * adaptive FEC's parity on top. The link drains a FIFO at its capacity and drops what
   * overflows the buffer, then loses packets at random. The client reports each lossy block
   * one round trip later; the round trip the host sees is the base plus the queue.
   */
  template<typename Link>
  sim_result_t simulate(int seconds, int requested_kbps, Link link_at, std::uint64_t seed = 1, std::int64_t base_rtt_ms = 4) {
    constexpr int fps = 60;
    constexpr double packet_bytes = 1024;
    adaptive_bitrate_t abr;
    adaptive_fec_t fec;
    video_loss_monitor_t monitor;
    rng_t rng {seed};
    sim_result_t result;

    struct pending_report_t {
      double due_ms;
      video_loss_monitor_t::report_t report;
    };

    std::deque<pending_report_t> reports;
    double queue_bytes = 0;
    int target = requested_kbps;
    int fec_percentage = 20;
    std::uint32_t frame_index = 0;

    for (int frame = 0; frame < seconds * fps; ++frame, ++frame_index) {
      const double now = frame * 1000.0 / fps;
      const auto now_ms = static_cast<std::int64_t>(now);
      const link_state_t link = link_at(now_ms);
      const double drain_bytes = link.capacity_kbps * 1000.0 / 8.0 / fps;
      const double buffer_bytes = link.capacity_kbps * 1000.0 / 8.0 * link.buffer_ms / 1000.0;

      // Deliver the reports that are due.
      while (!reports.empty() && reports.front().due_ms <= now) {
        monitor.on_report(reports.front().report);
        reports.pop_front();
      }

      // Encode and send this frame.
      const double frame_bytes = target * 1000.0 / 8.0 / fps;
      const auto data = static_cast<std::uint16_t>(std::max(1.0, std::ceil(frame_bytes / packet_bytes)));
      const auto parity = static_cast<std::uint16_t>(std::ceil(data * fec_percentage / 100.0));
      monitor.on_sent(data + parity, data);

      std::uint16_t lost_data = 0;
      std::uint16_t lost_parity = 0;
      for (int i = 0; i < data + parity; ++i) {
        bool lost = false;
        if (queue_bytes + packet_bytes > buffer_bytes + drain_bytes) {
          lost = true;
        } else {
          queue_bytes += packet_bytes;
        }
        if (!lost && rng.uniform() < link.random_loss) {
          lost = true;
        }
        if (lost) {
          (i < data ? lost_data : lost_parity) += 1;
        }
      }
      queue_bytes = std::max(0.0, queue_bytes - drain_bytes);
      const double queue_ms = queue_bytes * 8.0 / link.capacity_kbps;
      const auto rtt = base_rtt_ms + static_cast<std::int64_t>(queue_ms);

      if (lost_data + lost_parity > 0) {
        video_loss_monitor_t::report_t report {
          .frame_index = frame_index,
          .missing_before_highest = lost_data,
          .total_data = data,
          .total_parity = parity,
          .received_data = static_cast<std::uint16_t>(data - lost_data),
          .received_parity = static_cast<std::uint16_t>(parity - lost_parity),
        };
        reports.push_back({now + static_cast<double>(rtt), report});
      }

      fec_percentage = fec.percentage(monitor.sent_data_packets(), monitor.missing_packets(), monitor.reported_blocks(), now_ms, 20, 50);
      adaptive_bitrate_t::sample_t sample {
        .sent_data = monitor.sent_data_packets(),
        .missing = monitor.missing_packets(),
        .reported = monitor.reported_blocks(),
        .dropped_frames = monitor.dropped_frames(),
        .rtt_ms = rtt,
        .fec_percentage = fec_percentage,
      };
      target = abr.update(sample, now_ms, requested_kbps, requested_kbps / 10);

      if (frame % fps == fps - 1) {
        result.target_per_second.push_back(target);
        result.rtt_per_second.push_back(rtt);
      }
    }
    result.dropped_frames = monitor.dropped_frames();
    result.cuts = abr.cuts();
    return result;
  }

  int min_over(const std::vector<int> &values, std::size_t from, std::size_t to) {
    return *std::min_element(values.begin() + from, values.begin() + to);
  }

  int max_over(const std::vector<int> &values, std::size_t from, std::size_t to) {
    return *std::max_element(values.begin() + from, values.begin() + to);
  }

  double mean_over(const std::vector<int> &values, std::size_t from, std::size_t to) {
    double sum = 0;
    for (auto i = from; i < to; ++i) {
      sum += values[i];
    }
    return sum / static_cast<double>(to - from);
  }

  TEST(AdaptiveBitrateSim, ASteadyCleanLinkKeepsTheRequestedBitrate) {
    const auto result = simulate(60, 50000, [](std::int64_t) {
      return link_state_t {.capacity_kbps = 200000};
    });
    EXPECT_EQ(result.cuts, 0u);
    EXPECT_EQ(min_over(result.target_per_second, 0, 60), 50000);
  }

  TEST(AdaptiveBitrateSim, RandomWifiLossIsLeftToFec) {
    // 2% random loss on a link with room to spare: FEC repairs it, the bitrate stays.
    const auto result = simulate(60, 50000, [](std::int64_t) {
      return link_state_t {.capacity_kbps = 200000, .random_loss = 0.02};
    });
    EXPECT_EQ(result.cuts, 0u);
  }

  TEST(AdaptiveBitrateSim, SmallFramesWithSparseLossKeepTheirBitrate) {
    // 4 Mbps is about 8 packets a frame; lose roughly one packet every few frames.
    const auto result = simulate(60, 4000, [](std::int64_t) {
      return link_state_t {.capacity_kbps = 100000, .random_loss = 0.03};
    });
    EXPECT_EQ(result.cuts, 0u);
    EXPECT_EQ(min_over(result.target_per_second, 0, 60), 4000);
  }

  TEST(AdaptiveBitrateSim, ABurstCutsOnceAndRecovers) {
    // Half the packets lost for 300 ms at t=10 s, a Wi-Fi blip.
    const auto result = simulate(60, 50000, [](std::int64_t now_ms) {
      link_state_t link {.capacity_kbps = 200000};
      if (now_ms >= 10000 && now_ms < 10300) {
        link.random_loss = 0.5;
      }
      return link;
    });
    EXPECT_LE(result.cuts, 1u);
    // One cut, deeper than a quarter only by the parity adaptive FEC added for the burst.
    EXPECT_GE(min_over(result.target_per_second, 0, 60), 25000);
    EXPECT_EQ(result.target_per_second.back(), 50000);
  }

  TEST(AdaptiveBitrateSim, SustainedCongestionSettlesUnderTheCapacity) {
    // The client asks for 50 Mbps on a path that carries 20.
    const auto result = simulate(90, 50000, [](std::int64_t) {
      return link_state_t {.capacity_kbps = 20000};
    });
    ASSERT_GT(result.cuts, 0u);
    // Video plus parity has to fit: the controller settles around the capacity, probing a
    // little past it now and then ...
    EXPECT_LE(max_over(result.target_per_second, 45, 90), 22000);
    EXPECT_LE(mean_over(result.target_per_second, 45, 90), 20000);
    // ... without collapsing to the floor.
    EXPECT_GE(min_over(result.target_per_second, 45, 90), 8000);
  }

  TEST(AdaptiveBitrateSim, ACongestedPeriodRecoversWhenThePathClears) {
    // 15 Mbps from t=10 s to t=40 s, then plenty again.
    const auto result = simulate(100, 50000, [](std::int64_t now_ms) {
      link_state_t link {.capacity_kbps = 200000};
      if (now_ms >= 10000 && now_ms < 40000) {
        link.capacity_kbps = 15000;
      }
      return link;
    });
    EXPECT_LE(mean_over(result.target_per_second, 25, 40), 15000);
    EXPECT_EQ(result.target_per_second.back(), 50000);
    // The climb back after t=40 s never steps down.
    for (std::size_t i = 42; i < result.target_per_second.size(); ++i) {
      EXPECT_GE(result.target_per_second[i], result.target_per_second[i - 1]) << "second " << i;
    }
  }

  TEST(AdaptiveBitrateSim, ADeepBufferIsCaughtByTheRoundTrip) {
    // Bufferbloat: 1 s of buffer, 35 Mbps for a 50 Mbps stream. Nothing is lost for a while,
    // but the queue grows; the round trip shows it.
    const auto result = simulate(60, 50000, [](std::int64_t) {
      return link_state_t {.capacity_kbps = 35000, .buffer_ms = 1000};
    });
    ASSERT_GT(result.cuts, 0u);
    EXPECT_LE(result.target_per_second.back(), 35000);
    EXPECT_LT(result.rtt_per_second.back(), 200);
  }

  TEST(AdaptiveBitrateSim, ALongRoundTripDoesNotCascade) {
    // 80 ms base round trip: late reports about the old rate must not cut again and again.
    const auto result = simulate(45, 50000, [](std::int64_t now_ms) {
      link_state_t link {.capacity_kbps = 200000};
      if (now_ms >= 5000 && now_ms < 5500) {
        link.capacity_kbps = 20000;
      }
      return link;
    }, 7, 80);
    EXPECT_EQ(result.cuts, 1u);
    // Quick back to just under the rate that failed, then a slow creep to it.
    EXPECT_GE(result.target_per_second[20], 45000);
    EXPECT_EQ(result.target_per_second.back(), 50000);
  }

}  // namespace
