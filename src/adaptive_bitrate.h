/**
 * @file src/adaptive_bitrate.h
 * @brief Picks the encoder bitrate from what the client reports losing and how the round trip grows.
 */
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace stream {

  /**
   * Lowers the encoder bitrate when the path cannot carry the stream, and climbs back when it can.
   *
   * It reads the same evidence adaptive FEC does, plus the control connection's round trip:
   *
   * - the client's SS_FRAME_FEC_STATUS (0x5502) reports, as the cumulative counters of
   *   video_loss_monitor_t: data packets sent, packets missing, frames the client dropped;
   * - ENet's smoothed round trip of the control connection, which shares the path with the
   *   video, so a queue building on the path shows up there before anything is lost.
   *
   * Evidence is judged in one-second windows. A window needs at least min_packets data packets
   * before its loss ratio counts, and the ratio is measured against every data packet sent in
   * the window, never against one frame: one packet missing from an 8-packet frame is 12.5% of
   * that frame and 0.2% of a 60 fps second, and the first reading halved bitrate in a
   * Sunshine fork (lesj0610/Sunshine#18).
   *
   * Division of labour with adaptive_fec_t, so the two do not fight:
   *
   * - Loss that parity repaired, with a flat round trip, is link loss (Wi-Fi, a bad cable).
   *   Sending less does not cure it and parity does, so this controller leaves it to FEC.
   * - Frames the client could not rebuild, loss too heavy for parity to keep up with, or a
   *   queue standing on the path mean the stream is too big for the path. Parity cannot fix
   *   that (on a full queue it adds to the bytes that overflow it), so the bitrate goes down.
   * - A cut is computed on the wire rate, parity included: if FEC raised parity since the last
   *   change, the encoder pays for that parity out of its own share instead of on top of it.
   *
   * Control law: multiplicative decrease (cut_percent of the wire rate, at most halving in one
   * step), then additive increase after a hold. Climbing is quick up to just under the rate
   * that last failed and slow past it, so a path whose edge sits below the requested rate is
   * not hammered into loss every few seconds. After every change, evidence from the next
   * fence (at least min_fence_ms, more on a long round trip) is ignored: reports about frames
   * encoded at the old rate arrive late and must not count against the new one. The client's
   * requested bitrate is the ceiling and is never exceeded.
   *
   * Header-only and dependency-free so it can be unit tested without a session.
   */
  class adaptive_bitrate_t {
  public:
    /// Length of one evidence window.
    static constexpr std::int64_t window_ms = 1000;
    /// A window that ends more than this after it started (a stalled thread) is not evidence.
    static constexpr std::int64_t max_window_ms = 3000;
    /// A window with fewer data packets than this says nothing about loss.
    static constexpr std::uint64_t min_packets = 100;
    /// Frames the client could not rebuild, over the last two windows, that cut.
    static constexpr std::uint64_t dropped_frames_to_cut = 3;
    /// A loss ratio at or above this in two windows in a row cuts even when parity repaired it:
    /// adaptive FEC at its ceiling stops keeping up somewhere past it.
    static constexpr double heavy_loss = 0.10;
    /// A climb needs a window with less loss than this.
    static constexpr double clean_loss = 0.01;
    /// Round trip over its recent floor, in ms, that marks a standing queue (two windows in a row).
    static constexpr std::int64_t queue_congested_ms = 40;
    /// ... and below which the queue counts as drained, allowing a climb.
    static constexpr std::int64_t queue_drained_ms = 10;
    /// Windows the round-trip floor is remembered for, so a changed route can raise it.
    static constexpr std::size_t rtt_floor_windows = 30;
    /// A queue alone never cuts below this share of the requested bitrate: a queue that stands
    /// after the stream halved is someone else's traffic, not this stream's.
    static constexpr int queue_floor_percent = 50;
    /// One cut keeps this share of the wire rate ...
    static constexpr int cut_percent = 75;
    /// ... and never less than this share, whatever parity did meanwhile.
    static constexpr int max_cut_percent = 50;
    /// Evidence is ignored for this long after any change, or 2 x RTT + fence_margin_ms if longer.
    static constexpr std::int64_t min_fence_ms = 750;
    static constexpr std::int64_t fence_margin_ms = 250;
    /// After a cut, no climb before this.
    static constexpr std::int64_t hold_after_cut_ms = 3000;
    /// Climb step, as a share of the requested bitrate: quick below the failed rate ...
    static constexpr int fast_step_divisor = 16;
    /// ... and slow within near_bad_percent of it or past it, no more often than near_step_ms.
    static constexpr int slow_step_divisor = 40;
    static constexpr int near_bad_percent = 90;
    static constexpr std::int64_t near_step_ms = 4000;
    /// A failed rate is forgotten after this long without a cut.
    static constexpr std::int64_t forget_bad_ms = 60000;

    /// Why the last change was made.
    enum class reason_e {
      none,
      unrecoverable,  ///< The client dropped frames parity could not rebuild.
      heavy_loss,  ///< More loss than parity keeps up with.
      queue,  ///< The round trip stood well above its floor.
      climb,  ///< A clean window let the rate climb.
    };

    /// What the session hands the controller on each call. Counters are cumulative.
    struct sample_t {
      /// Data packets sent (video_loss_monitor_t::sent_data_packets()).
      std::uint64_t sent_data {0};
      /// Packets the client reported missing (video_loss_monitor_t::missing_packets()).
      std::uint64_t missing {0};
      /// Blocks the client reported on; zero means it never sent SS_FRAME_FEC_STATUS.
      std::uint64_t reported {0};
      /// Frames the client could not rebuild (video_loss_monitor_t::dropped_frames()).
      std::uint64_t dropped_frames {0};
      /// Smoothed control-connection round trip in ms, negative when unknown.
      std::int64_t rtt_ms {-1};
      /// Parity percentage the next frame is sent with.
      int fec_percentage {0};
    };

    /**
     * The bitrate the encoder should use, in kbps.
     * @param sample The counters as they stand.
     * @param now_ms Monotonic milliseconds.
     * @param requested_kbps The client's requested bitrate: the ceiling, and the start.
     * @param floor_kbps Never go below this (clamped to the requested bitrate).
     */
    int update(const sample_t &sample, std::int64_t now_ms, int requested_kbps, int floor_kbps) {
      changed = false;
      if (requested_kbps <= 0) {
        current = requested_kbps;
        return current;
      }
      const auto floor = std::clamp(floor_kbps, 1, requested_kbps);

      if (requested != requested_kbps) {
        // A new session or a new requested rate: start over at the ceiling.
        reset(requested_kbps, sample, now_ms);
      }
      current = std::clamp(current, floor, requested);

      if (sample.rtt_ms >= 0) {
        window_min_rtt = std::min(window_min_rtt, sample.rtt_ms);
        last_rtt = sample.rtt_ms;
      }

      const auto elapsed = now_ms - window_start_ms;
      if (elapsed < window_ms) {
        return current;
      }
      close_window(sample, now_ms, elapsed, floor);
      return current;
    }

    /// The bitrate last returned, in kbps.
    int target_kbps() const {
      return current;
    }

    /// True when the last update() changed the bitrate.
    bool just_changed() const {
      return changed;
    }

    /// Why the last change was made.
    reason_e last_reason() const {
      return reason;
    }

    /// Changes made so far, for the session summary.
    unsigned int cuts() const {
      return cut_count;
    }

    unsigned int climbs() const {
      return climb_count;
    }

    static const char *to_string(reason_e value) {
      switch (value) {
        case reason_e::unrecoverable:
          return "frames the client could not rebuild";
        case reason_e::heavy_loss:
          return "loss heavier than parity can repair";
        case reason_e::queue:
          return "a queue building on the path";
        case reason_e::climb:
          return "a clean link";
        case reason_e::none:
          break;
      }
      return "none";
    }

  private:
    struct window_t {
      bool valid {false};
      bool fenced {false};
      bool trusted {false};
      double loss {0};
      std::uint64_t dropped {0};
      bool queue {false};
    };

    void reset(int requested_kbps, const sample_t &sample, std::int64_t now_ms) {
      requested = requested_kbps;
      current = requested_kbps;
      fec_at_change = sample.fec_percentage;
      last = sample;
      window_start_ms = now_ms;
      window_min_rtt = std::numeric_limits<std::int64_t>::max();
      rtt_floors.fill(-1);
      rtt_floor_next = 0;
      previous = {};
      fence_until_ms = now_ms;
      hold_until_ms = now_ms;
      bad_kbps = 0;
      bad_at_ms = 0;
      last_climb_ms = now_ms;
    }

    std::int64_t rtt_floor() const {
      std::int64_t floor = -1;
      for (const auto value : rtt_floors) {
        if (value >= 0 && (floor < 0 || value < floor)) {
          floor = value;
        }
      }
      return floor;
    }

    void close_window(const sample_t &sample, std::int64_t now_ms, std::int64_t elapsed, int floor) {
      window_t window;
      window.valid = elapsed <= max_window_ms;
      window.fenced = window_start_ms < fence_until_ms;

      const auto delta_sent = sample.sent_data - last.sent_data;
      const auto delta_missing = sample.missing - last.missing;
      window.dropped = sample.dropped_frames - last.dropped_frames;
      const bool reports = sample.reported > 0;
      window.trusted = reports && delta_sent >= min_packets;
      if (window.trusted) {
        window.loss = static_cast<double>(delta_missing) / static_cast<double>(delta_sent);
      }

      std::int64_t queue_ms = -1;
      if (window_min_rtt != std::numeric_limits<std::int64_t>::max()) {
        rtt_floors[rtt_floor_next] = window_min_rtt;
        rtt_floor_next = (rtt_floor_next + 1) % rtt_floors.size();
        queue_ms = last_rtt - rtt_floor();
      }
      // A queue says something only while this stream is sending: a still picture sends next
      // to nothing, so a queue then is somebody else's.
      window.queue = queue_ms >= queue_congested_ms && delta_sent >= min_packets;

      last = sample;
      window_start_ms = now_ms;
      window_min_rtt = std::numeric_limits<std::int64_t>::max();

      const auto prior = previous;
      previous = window;
      if (!window.valid || window.fenced) {
        // A stall is not evidence, and a fenced window is about frames sent at the old rate.
        previous.valid = false;
        return;
      }

      const bool prior_usable = prior.valid && !prior.fenced;
      reason_e cut = reason_e::none;
      if (window.dropped + (prior_usable ? prior.dropped : 0) >= dropped_frames_to_cut) {
        cut = reason_e::unrecoverable;
      } else if (window.trusted && window.loss >= heavy_loss && prior_usable && prior.trusted && prior.loss >= heavy_loss) {
        cut = reason_e::heavy_loss;
      } else if (window.queue && prior_usable && prior.queue) {
        cut = reason_e::queue;
      }

      if (cut != reason_e::none) {
        apply_cut(cut, sample, now_ms, floor);
        return;
      }

      const bool loss_clean = !reports || (window.trusted && window.loss < clean_loss && window.dropped == 0);
      const bool queue_clean = queue_ms < 0 || queue_ms < queue_drained_ms;
      // A climb needs traffic to prove anything: a still picture would pass any rate.
      const bool busy = delta_sent >= min_packets;
      const bool any_signal = reports || queue_ms >= 0;
      if (current < requested && any_signal && busy && loss_clean && queue_clean && now_ms >= hold_until_ms) {
        climb(sample, now_ms);
      }
    }

    void apply_cut(reason_e why, const sample_t &sample, std::int64_t now_ms, int floor) {
      // Cut the wire rate: parity added since the last change comes out of the video share.
      const auto fec_then = std::max(fec_at_change, 0);
      const auto fec_now = std::max(sample.fec_percentage, 0);
      auto wire_share = static_cast<double>(cut_percent) / 100.0 * (100.0 + fec_then) / (100.0 + fec_now);
      wire_share = std::max(wire_share, static_cast<double>(max_cut_percent) / 100.0);
      auto lowest = floor;
      if (why == reason_e::queue) {
        lowest = std::max(floor, static_cast<int>(static_cast<std::int64_t>(requested) * queue_floor_percent / 100));
      }
      const auto target = std::max(lowest, static_cast<int>(current * wire_share));
      start_fence(sample, now_ms);
      if (target >= current) {
        return;
      }
      // Remember the rate that failed, unless a deeper failure is still fresh.
      if (bad_kbps == 0 || current < bad_kbps || now_ms - bad_at_ms >= forget_bad_ms) {
        bad_kbps = current;
      }
      bad_at_ms = now_ms;
      current = target;
      hold_until_ms = now_ms + hold_after_cut_ms;
      fec_at_change = sample.fec_percentage;
      reason = why;
      changed = true;
      ++cut_count;
    }

    void climb(const sample_t &sample, std::int64_t now_ms) {
      if (bad_kbps != 0 && now_ms - bad_at_ms >= forget_bad_ms) {
        bad_kbps = 0;
      }
      if (bad_kbps != 0 && current >= bad_kbps) {
        // The rate that failed has carried a clean stream since the last step: the edge has
        // moved, so climb at the usual pace again.
        bad_kbps = 0;
      }
      const auto fast = std::max(1, requested / fast_step_divisor);
      const auto slow = std::max(1, requested / slow_step_divisor);
      int step = fast;
      if (bad_kbps != 0 && static_cast<std::int64_t>(current) + fast > static_cast<std::int64_t>(bad_kbps) * near_bad_percent / 100) {
        // Near the rate that failed: creep, and only now and then.
        if (now_ms - last_climb_ms < near_step_ms) {
          return;
        }
        step = slow;
        if (current < bad_kbps * near_bad_percent / 100) {
          step = std::max(slow, bad_kbps * near_bad_percent / 100 - current);
        }
      }
      current = std::min(requested, current + step);
      last_climb_ms = now_ms;
      fec_at_change = sample.fec_percentage;
      start_fence(sample, now_ms);
      reason = reason_e::climb;
      changed = true;
      ++climb_count;
    }

    void start_fence(const sample_t &sample, std::int64_t now_ms) {
      const auto rtt = sample.rtt_ms >= 0 ? sample.rtt_ms : 0;
      fence_until_ms = now_ms + std::max(min_fence_ms, 2 * rtt + fence_margin_ms);
      // The window that starts now is entirely fenced; so is the next one that begins before
      // the fence ends.
      previous.valid = false;
    }

    int requested {0};
    int current {0};
    int fec_at_change {0};
    sample_t last {};
    std::int64_t window_start_ms {0};
    std::int64_t window_min_rtt {std::numeric_limits<std::int64_t>::max()};
    std::int64_t last_rtt {-1};
    std::array<std::int64_t, rtt_floor_windows> rtt_floors {};
    std::size_t rtt_floor_next {0};
    window_t previous {};
    std::int64_t fence_until_ms {0};
    std::int64_t hold_until_ms {0};
    /// The rate the last cut was made from, zero when none is remembered.
    int bad_kbps {0};
    std::int64_t bad_at_ms {0};
    std::int64_t last_climb_ms {0};
    reason_e reason {reason_e::none};
    bool changed {false};
    unsigned int cut_count {0};
    unsigned int climb_count {0};
  };

}  // namespace stream
