/**
 * @file src/video_fec_budget.h
 * @brief How much FEC a frame too large for the protocol's FEC blocks can keep.
 */
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace stream {

  /// The video packet header has 2 bits for the FEC block count.
  constexpr std::size_t max_fec_blocks = 4;

  /// Reed-Solomon over GF(2^8): data and parity shards of one FEC block together.
  constexpr std::size_t max_fec_block_shards = 255;

  /**
   * The FEC percentage for a frame that needs more than `max_fec_blocks`
   * blocks at the configured percentage.
   *
   * Such a frame is split into `max_fec_blocks` blocks anyway. Sending it
   * with no parity at all means a single lost packet drops the frame, and
   * these frames are mostly key frames, which the frames after them need.
   * Instead keep the largest percentage whose shards still fit every block.
   * The client reads the percentage from each packet's FEC info, so it needs
   * nothing new.
   *
   * @param data_packets The frame's data packets.
   * @param configured The configured FEC percentage, the most this returns.
   * @param min_parity The client's minimum parity packets per block; the
   *        encoder raises a block's parity to it, so it has to fit too.
   * @return The percentage, or 0 when no parity fits.
   */
  constexpr int large_frame_fec_percentage(std::size_t data_packets, int configured, int min_parity) {
    if (data_packets == 0 || configured <= 0) {
      return 0;
    }
    // The frame is cut into blocks of a whole number of packets; the last
    // block can hold one more than the others.
    const std::size_t block_data = (data_packets + max_fec_blocks - 1) / max_fec_blocks + 1;
    if (block_data >= max_fec_block_shards) {
      return 0;
    }
    const std::size_t room = max_fec_block_shards - block_data;
    if (min_parity > 0 && room < static_cast<std::size_t>(min_parity)) {
      return 0;
    }
    // parity = ceil(block_data * percentage / 100) stays within `room` while
    // percentage <= room * 100 / block_data.
    const auto fits = static_cast<int>(room * 100 / block_data);
    return std::min(configured, fits);
  }

  /**
   * The largest frame, in data packets, that still gets parity at all.
   *
   * Four blocks of at most 255 shards each is a hard ceiling: past it the
   * encoder cannot add a single parity packet, so one lost packet drops the
   * frame. Raising the FEC percentage does not raise the ceiling, it lowers
   * it, because every block then needs more of its shards for parity.
   *
   * @param fecPercentage The percentage the frame is encoded with.
   */
  constexpr std::size_t fec_fit_data_packets(int fecPercentage) {
    if (fecPercentage <= 0) {
      return max_fec_blocks * max_fec_block_shards;
    }
    // Same solution as the packager: D = 255 / (1 + F), in shards.
    const std::size_t data_per_block = (max_fec_block_shards * 100) / (100 + static_cast<std::size_t>(fecPercentage));
    return max_fec_blocks * data_per_block;
  }

  /**
   * How fast to send a frame that the FEC blocks cannot cover.
   *
   * Such a frame leaves unprotected, and at the wire rate its packets all
   * arrive together, which is what overruns the queue that loses them. The
   * session's bitrate is the rate the link is expected to sustain, so sending
   * the frame at a multiple of it trades a little latency for not losing a
   * key frame the frames after it need.
   *
   * @param bitrate_kbps The session's video bitrate, in kilobits per second.
   * @param blocksize The size of one video packet's payload, in bytes.
   * @param multiplier How many times the session bitrate to allow.
   * @return Packets to send per millisecond, never below 1, or 0 for no cap.
   */
  constexpr std::size_t burst_packets_in_1ms(std::size_t bitrate_kbps, std::size_t blocksize, int multiplier) {
    if (bitrate_kbps == 0 || blocksize == 0 || multiplier <= 0) {
      return 0;
    }
    //  kilobits        times    bits/ms    bytes   packets
    //  per second               per ms
    const auto packets = bitrate_kbps * static_cast<std::size_t>(multiplier) / 8 / blocksize;
    return packets == 0 ? 1 : packets;
  }

  /**
   * How many packets one frame is allowed to be at the session bitrate.
   *
   * The bitrate is an average over the whole stream, so this is the frame's
   * share of it. It is not a limit the encoder enforces — rate control lets a
   * frame borrow against the frames around it — it is what separates a frame
   * that is simply late for its size from one that is a burst.
   *
   * @return Packets per frame, or 0 when there is no bitrate to go by.
   */
  constexpr std::size_t frame_budget_packets(std::size_t bitrate_kbps, std::size_t blocksize, int framerate) {
    if (bitrate_kbps == 0 || blocksize == 0 || framerate <= 0) {
      return 0;
    }
    //  kilobits     bytes          bytes      packets
    //  per second   per second     per frame  per frame
    const auto bytes_per_frame = bitrate_kbps * 1000 / 8 / static_cast<std::size_t>(framerate);
    const auto packets = bytes_per_frame / blocksize;
    return packets == 0 ? 1 : packets;
  }

  /// A frame has to be this many times its budget before it is paced at all.
  constexpr std::size_t oversize_frame_factor = 2;

  /// The most frame intervals an oversized frame may be spread across.
  constexpr std::size_t max_oversize_spread_intervals = 2;

  /**
   * The deadline, in milliseconds, by which a frame that carries no parity
   * must have arrived.
   *
   * Such a frame dies from a single lost packet, and a wire-rate burst is
   * what overruns the client's receive queue and loses the packets, so it is
   * spread instead — but the client starts asking for a key frame again about
   * 200 ms after a loss (its IDR retry floor), and a frame still trickling in
   * past that point is a frame the client has moved on from. 150 ms keeps the
   * spread inside that horizon with room to spare.
   */
  constexpr std::size_t unparitized_frame_deadline_ms = 150;

  /**
   * The rate to pace one frame at, in packets per millisecond.
   *
   * Ordinary frames are not paced at all: measured against a wire-rate cap,
   * pacing them cost about 2 ms of end-to-end latency and changed nothing,
   * because the frames that get lost are the bursts, not the steady stream.
   *
   * A frame many times its budget is a burst, and how it is paced depends on
   * whether it carries parity:
   *
   * - With parity, FEC repairs the odd lost packet, so the frame gets the
   *   faster of two rates: the one that drains it within
   *   `max_oversize_spread_intervals` frame intervals, which keeps the
   *   backlog bounded, and a multiple of the session bitrate.
   * - Without parity — the frames too large for the protocol's FEC blocks —
   *   one lost packet drops the frame no matter what, and spreading it past
   *   the point of no return would trade a survivable late frame for a dead
   *   one. It gets the slower rate instead: a multiple of the session
   *   bitrate, which is what the link and the client's receive queue are
   *   expected to absorb, never so slow that the frame arrives after
   *   `unparitized_frame_deadline_ms`. The broadcast thread sends each frame
   *   contiguously before the next one starts, so the client's assembler
   *   waits for the whole spread rather than declaring it lost.
   *
   * @param fec_percentage The percentage this frame actually leaves with,
   *        after the packager's reduction for oversized frames; 0 means no
   *        parity fits and one lost packet drops the frame.
   * @return Packets per millisecond, or 0 for no cap.
   */
  constexpr std::size_t paced_packets_in_1ms(std::size_t bitrate_kbps, std::size_t blocksize, int multiplier, std::size_t frame_packets, int framerate, int fec_percentage) {
    const auto budget = frame_budget_packets(bitrate_kbps, blocksize, framerate);
    if (budget == 0 || multiplier <= 0 || frame_packets <= oversize_frame_factor * budget) {
      return 0;
    }

    const auto paced = burst_packets_in_1ms(bitrate_kbps, blocksize, multiplier);

    if (fec_percentage <= 0) {
      // Rounded up: a truncated rate arrives a hair late every time.
      const auto deadline_rate = (frame_packets + unparitized_frame_deadline_ms - 1) / unparitized_frame_deadline_ms;
      return std::max(paced, deadline_rate);
    }

    //  packets   budget    frame intervals this
    //            /frame    frame needs, capped
    const auto intervals = std::min((frame_packets + budget - 1) / budget, max_oversize_spread_intervals);

    // Rounded up: a truncated rate arrives a hair late every time.
    const auto spread_rate = (frame_packets * static_cast<std::size_t>(framerate) + 1000 * intervals - 1) / (1000 * intervals);
    return std::max(spread_rate, paced);
  }

}  // namespace stream
