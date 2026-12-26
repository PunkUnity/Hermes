/**
 * @file src/video_rate_control.h
 * @brief Bitrate and video buffering arithmetic shared by the encoders.
 */
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace video::rate_control {
  /// Store a non-negative rate or buffer size in a protocol or encoder field.
  template<typename Field>
  constexpr Field clamp(std::int64_t value) {
    static_assert(std::numeric_limits<Field>::is_integer && std::numeric_limits<Field>::digits <= 32);
    constexpr std::int64_t maximum = std::numeric_limits<Field>::max();
    return static_cast<Field>(std::clamp(value, std::int64_t {0}, maximum));
  }

  constexpr std::int64_t bits_per_second(int kilobits_per_second) {
    return std::int64_t {kilobits_per_second} * 1'000;
  }

  /**
   * @brief The encoder bitrate that keeps a stream within a wire rate.
   *
   * Takes out the share of the wire rate that FEC parity, audio and packet
   * and control overhead use. Session setup does this to the bitrate a
   * client configured, and an adaptive client's recommendation is a wire
   * rate too, so it goes through the same arithmetic before it reaches the
   * encoder.
   * @param wire_kbps The rate the whole stream may use on the wire.
   * @param fec_percentage The configured FEC parity percentage. Above 80 the
   *                       parity is not taken out, as session setup does.
   * @param audio_channels The stream's audio channel count.
   * @param audio_high_quality Whether audio uses the high quality bitrate.
   * @return The encoder bitrate in kbps.
   */
  constexpr std::int64_t encoder_budget_kbps(std::int64_t wire_kbps, int fec_percentage, int audio_channels, bool audio_high_quality) {
    auto kbps = wire_kbps;

    // Keep video and its parity shards within the wire rate. The float
    // division matches what session setup always did.
    if (fec_percentage <= 80) {
      kbps /= 100.f / (100 - fec_percentage);
    }

    // Audio uses 256 kbps per channel in high quality mode and 96 kbps
    // otherwise, capped at a 20% reduction.
    const std::int64_t audio_kbps = std::int64_t {audio_high_quality ? 256 : 96} * audio_channels;
    kbps -= std::min(audio_kbps, kbps / 5);

    // A/V packet overhead and control traffic: 500 kbps, capped at 10%.
    kbps -= std::min(std::int64_t {500}, kbps / 10);

    return kbps;
  }

  /// One frame of bits plus the configured VBV increase, bounded by the encoder field.
  template<typename Field>
  constexpr Field vbv_buffer_bits(std::int64_t bitrate, int framerate, int percentage_increase = 0) {
    // Cap the base frame first. If it already exceeds the field, any positive
    // increase would saturate there anyway. The 32-bit base also keeps the
    // intermediate product within int64_t.
    const std::int64_t frame = clamp<Field>(bitrate / std::max(framerate, 1));
    return clamp<Field>(frame + frame * std::max(percentage_increase, 0) / 100);
  }
}  // namespace video::rate_control
