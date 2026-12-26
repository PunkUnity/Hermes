/**
 * @file tests/unit/test_video_fec_budget.cpp
 * @brief The FEC a frame too large for the protocol's FEC blocks can keep.
 */
#include "../tests_common.h"

#include <src/video_fec_budget.h>

using stream::burst_packets_in_1ms;
using stream::frame_budget_packets;
using stream::max_oversize_spread_intervals;
using stream::paced_packets_in_1ms;
using stream::unparitized_frame_deadline_ms;
using stream::fec_fit_data_packets;
using stream::large_frame_fec_percentage;
using stream::max_fec_block_shards;
using stream::max_fec_blocks;

TEST(VideoFecBudget, KeepsWhatFitsInsteadOfNothing) {
  // Frames seen on an RX 9070 XT at 80 Mbps: 866 and 937 packets of 1040 bytes.
  EXPECT_EQ(large_frame_fec_percentage(866, 20, 0), 16);
  EXPECT_EQ(large_frame_fec_percentage(937, 20, 0), 8);
}

TEST(VideoFecBudget, NeverMoreThanConfigured) {
  EXPECT_EQ(large_frame_fec_percentage(800, 5, 0), 5);
  EXPECT_EQ(large_frame_fec_percentage(800, 0, 0), 0);
}

TEST(VideoFecBudget, NothingWhenNoParityFits) {
  // 1100 packets is 276 per block: more data than a block can hold.
  EXPECT_EQ(large_frame_fec_percentage(1100, 20, 0), 0);
  // 990 packets leaves room for 6 parity packets per block, under a minimum of 8.
  EXPECT_EQ(large_frame_fec_percentage(990, 20, 8), 0);
  EXPECT_EQ(large_frame_fec_percentage(0, 20, 0), 0);
}

TEST(VideoFecBudget, ParityAlwaysFitsEveryBlock) {
  for (std::size_t packets = 1; packets <= 1100; ++packets) {
    const int percentage = large_frame_fec_percentage(packets, 255, 0);
    // The largest block, as the frame is split: ceil(packets / blocks), plus one for the last.
    const std::size_t block = (packets + max_fec_blocks - 1) / max_fec_blocks + 1;
    const std::size_t parity = (block * percentage + 99) / 100;
    if (percentage > 0) {
      EXPECT_LE(block + parity, max_fec_block_shards) << packets << " packets at " << percentage << '%';
    }
  }
}

TEST(VideoFecBudget, FitCeilingShrinksAsParityGrows) {
  // The ceiling is the packager's own solution for 4 blocks of 255 shards.
  EXPECT_EQ(fec_fit_data_packets(0), max_fec_blocks * max_fec_block_shards);
  EXPECT_EQ(fec_fit_data_packets(20), 848);
  EXPECT_EQ(fec_fit_data_packets(28), 796);
  EXPECT_EQ(fec_fit_data_packets(5), 968);
  // Lowering the percentage buys protection for a bigger frame, not less.
  EXPECT_LT(fec_fit_data_packets(28), fec_fit_data_packets(5));
}

TEST(VideoFecBudget, FitCeilingMatchesThePackager) {
  // Anything at or under the ceiling needs at most max_fec_blocks blocks, using
  // the same shard count stream.cpp splits the frame with.
  for (int percentage : {1, 5, 20, 28, 50}) {
    const std::size_t per_block = (max_fec_block_shards * 100) / (100 + (std::size_t) percentage);
    for (std::size_t packets = 1; packets <= fec_fit_data_packets(percentage); ++packets) {
      const std::size_t blocks = (packets + per_block - 1) / per_block;
      EXPECT_LE(blocks, max_fec_blocks) << packets << " packets at " << percentage << '%';
    }
  }
}

TEST(VideoFecBudget, BurstPacingFollowsTheSessionBitrate) {
  // 60 Mbps at 1040 byte packets, three times the session bitrate.
  EXPECT_EQ(burst_packets_in_1ms(60000, 1040, 3), 21);
  // The wire-rate pacing in stream.cpp is 95 packets/ms at this packet size,
  // so the burst frames are the ones that were 4x over the link's rate.
  EXPECT_LT(burst_packets_in_1ms(60000, 1040, 3), (std::size_t) (1000000000LL * 80 / 100 / 1000 / 1040 / 8));
  EXPECT_EQ(burst_packets_in_1ms(60000, 1040, 2), 14);
  // 0 is the knob's "no cap" value.
  EXPECT_EQ(burst_packets_in_1ms(60000, 1040, 0), 0);
  EXPECT_EQ(burst_packets_in_1ms(0, 1040, 3), 0);
  // A tiny bitrate still sends something.
  EXPECT_EQ(burst_packets_in_1ms(500, 1040, 1), 1);
}

TEST(VideoFecBudget, FrameBudgetIsTheBitratesSharePerFrame) {
  // 60 Mbps at 60 fps is 125000 bytes a frame, 120 packets of 1040 bytes.
  EXPECT_EQ(frame_budget_packets(60000, 1040, 60), 120);
  EXPECT_EQ(frame_budget_packets(60000, 1392, 60), 89);
  EXPECT_EQ(frame_budget_packets(0, 1040, 60), 0);
  EXPECT_EQ(frame_budget_packets(60000, 1040, 0), 0);
}

TEST(VideoFecBudget, OnlyBurstFramesArePaced) {
  // A frame inside two times its budget leaves at the wire rate; pacing the
  // steady stream measured as pure latency.
  EXPECT_EQ(paced_packets_in_1ms(60000, 1040, 3, 120, 60, 5), 0);
  EXPECT_EQ(paced_packets_in_1ms(60000, 1040, 3, 240, 60, 5), 0);
  // No bitrate, or the knob's 0 value, means no pacing either.
  EXPECT_EQ(paced_packets_in_1ms(0, 1040, 3, 1000, 60, 5), 0);
  EXPECT_EQ(paced_packets_in_1ms(60000, 1040, 0, 1000, 60, 5), 0);
  // The same holds without parity: the threshold is about being a burst, not
  // about protection.
  EXPECT_EQ(paced_packets_in_1ms(60000, 1040, 3, 240, 60, 0), 0);
}

TEST(VideoFecBudget, BurstFrameIsSpreadOverTwoFrameIntervals) {
  // A 1000 packet key frame at this bitrate is 8 times its budget, so it is
  // spread over the 2 intervals the cap allows: 1000 packets over 33 ms.
  const auto rate = paced_packets_in_1ms(60000, 1040, 3, 1000, 60, 5);
  EXPECT_EQ(rate, 30);
  EXPECT_GE(rate * 1000 * max_oversize_spread_intervals / 60, 1000u);
  // A frame just over the threshold is paced at the bitrate multiple instead,
  // because draining it inside two intervals is already faster than that.
  EXPECT_EQ(paced_packets_in_1ms(60000, 1040, 3, 300, 60, 5), 21);
  // Under any choice the paced rate stays under the old wire ceiling, which is
  // the whole point: the burst no longer leaves as one wall of packets.
  EXPECT_LT(rate, (std::size_t) (1000000000LL * 80 / 100 / 1000 / 1040 / 8));
}

TEST(VideoFecBudget, UnparitizedBurstIsSpreadAtTheLinkRate) {
  // Real session numbers: 74988 kbps, 1392-byte packets, 3x multiplier — the
  // link-absorption rate is 20 packets/ms. A frame the packager left without
  // parity dies from one lost packet no matter what, so a wire-rate burst is
  // pure downside: it overruns the client's receive queue and loses packets
  // that nothing can repair.
  //
  // The 1682 KiB overshoot of 2026-12-19 (1224 packets) used to be paced at
  // the two-interval rate, 37 packets/ms — above what the client's 2 MiB
  // queue absorbs; the client lost 118 of its packets and the frame died.
  // It now leaves at the link rate: ~61 ms, queue-safe.
  EXPECT_EQ(paced_packets_in_1ms(74988, 1392, 3, 1224, 60, 0), 20);
  // The 4016 KiB overshoot (2922 packets) used to leave at ~wire rate
  // (88 packets/ms). It now drains inside the 150 ms deadline at 20.
  EXPECT_EQ(paced_packets_in_1ms(74988, 1392, 3, 2922, 60, 0), 20);
  EXPECT_LE((2922 + 20 - 1) / 20, unparitized_frame_deadline_ms);
  // A frame too large even for that at the link rate is paced at exactly the
  // deadline rate, never slower: 6000 packets in 150 ms is 40 packets/ms.
  EXPECT_EQ(paced_packets_in_1ms(74988, 1392, 3, 6000, 60, 0), 40);
  // With parity the old tradeoff stands — the two-interval rate when it is
  // the faster of the two, because FEC repairs what the burst loses.
  EXPECT_EQ(paced_packets_in_1ms(74988, 1392, 3, 2922, 60, 1), 88);
}
