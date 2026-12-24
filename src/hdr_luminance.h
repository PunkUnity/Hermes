/**
 * @file src/hdr_luminance.h
 * @brief The luminance of the client's HDR screen, as /launch and /resume name it.
 */
#pragma once

// standard includes
#include <charconv>
#include <cstdint>
#include <optional>
#include <string_view>
#include <system_error>

namespace video {
  /** In the units of the kernel's `hdr_output_metadata`. Zero means not given. */
  struct hdr_luminance_t {
    std::uint32_t max {};  ///< cd/m², 100 to 10000.
    std::uint32_t min {};  ///< 0.0001 cd/m².

    bool operator==(const hdr_luminance_t &) const = default;
  };

  /**
   * @brief Read the luminance a client sent, each part empty when it sent none.
   *
   * It describes one screen, so a malformed part or parts that contradict each
   * other void all of it. A minimum of 0 can mean black or unknown, and is kept
   * as not given. The frame average is only checked: KWin would save it as the
   * SDR brightness of the output, for every later client too.
   */
  inline std::optional<hdr_luminance_t> parse_hdr_luminance(std::string_view max, std::string_view max_frame_average, std::string_view min) {
    const auto parse = [](std::string_view text, std::uint32_t &value) {
      const auto end = text.data() + text.size();
      const auto [ptr, error] = std::from_chars(text.data(), end, value);
      return error == std::errc {} && ptr == end;
    };

    hdr_luminance_t screen;
    std::uint32_t average = 0;
    if (!parse(max, screen.max) || screen.max < 100 || screen.max > 10000 ||
        (!max_frame_average.empty() && !parse(max_frame_average, average)) ||
        (!min.empty() && !parse(min, screen.min)) ||
        average > screen.max || screen.min >= screen.max * 10000) {
      return std::nullopt;
    }
    // An EDID has no code for a minimum above a hundredth of the peak. Leave it
    // out; the peak is still good.
    if (screen.min > screen.max * 100) {
      screen.min = 0;
    }
    return screen;
  }
}  // namespace video
