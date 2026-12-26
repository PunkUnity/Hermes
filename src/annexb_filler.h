/**
 * @file src/annexb_filler.h
 * @brief Removing filler data units from an Annex B H.264 or HEVC frame.
 */
#pragma once

#include "annexb.h"

namespace video::annexb {

  /// Which bitstream syntax a frame uses.
  enum class codec_e {
    h264,
    hevc,
  };

  namespace detail {
    /// Filler data: H.264 nal_unit_type 12, HEVC nal_unit_type 38 (FD_NUT).
    inline bool is_filler(std::uint8_t header, codec_e codec) {
      return codec == codec_e::h264 ? (header & 0x1f) == 12 : ((header >> 1) & 0x3f) == 38;
    }
  }  // namespace detail

  /**
   * Remove the filler data units from an Annex B frame, in place.
   *
   * In CBR, radeonsi pads H.264 and HEVC frames with filler data up to the
   * target bitrate, and FFmpeg has no option to turn that off: a still
   * screen streams at the full bitrate, nearly all of it filler. A decoder
   * discards filler data, so the client has no use for it.
   *
   * A unit runs from the zero bytes before its start code to the zero bytes
   * before the next one. A unit never ends in a zero byte, so those zeros are
   * framing, and removing a unit with them leaves its neighbours exactly as
   * they were. The payload is escaped, so a start code only ever marks a
   * unit. Kept units move only when something before them was removed.
   *
   * @return The frame's size without filler. A frame with no filler, or
   *         with nothing but filler, is left whole and `size` is returned.
   */
  inline std::size_t strip_filler_data(std::uint8_t *data, std::size_t size, codec_e codec) {
    auto code = find_start_code(data, 0, size);
    if (code == size) {
      return size;
    }

    std::size_t begin = 0;
    std::size_t kept = 0;
    bool removed = false;
    bool anything_else = false;
    while (begin < size) {
      const auto header = code + 3;
      const auto next_code = header < size ? find_start_code(data, header, size) : size;
      auto next_begin = next_code;
      while (next_code < size && next_begin > header && data[next_begin - 1] == 0) {
        --next_begin;
      }

      if (header >= size || detail::is_filler(data[header], codec)) {
        removed = true;
      } else {
        if (kept != begin) {
          std::memmove(data + kept, data + begin, next_begin - begin);
        }
        kept += next_begin - begin;
        anything_else = true;
      }

      begin = next_begin;
      code = next_code;
    }

    return removed && anything_else ? kept : size;
  }

  /**
   * Look for filler data units without touching the frame.
   *
   * Stripping rewrites the frame in place, and for a reference-counted packet
   * that starts with a copy of the whole frame. Only radeonsi pads frames this
   * way, so an encoder that never emits filler should not pay for that copy on
   * every frame: ask this question first.
   *
   * @return True when a filler data unit starts in the frame, or a start code
   *         is cut off at its end, which is what the strip removes. A frame of
   *         nothing but filler answers true and is left whole, so a true here
   *         can cost a copy for nothing; a false never skips a real removal.
   */
  inline bool has_filler_data(const std::uint8_t *data, std::size_t size, codec_e codec) {
    auto code = find_start_code(data, 0, size);
    while (code < size) {
      const auto header = code + 3;
      if (header >= size) {
        // A start code with nothing after it: the strip drops it.
        return true;
      }
      if (detail::is_filler(data[header], codec)) {
        return true;
      }
      code = find_start_code(data, header, size);
    }
    return false;
  }

}  // namespace video::annexb
