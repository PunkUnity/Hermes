/**
 * @file src/hdt_feedback.h
 * @brief Hestia's experimental HDT receiver feedback v1 and bitrate advice.
 *
 * Wire contract: hestia-rs docs/hdt-feedback.md ("Receiver report",
 * "Optional bitrate advice", "Hermes receiver contract"). Both messages travel
 * on the negotiated encrypted control stream as inner types 0x4844 (64-byte
 * `HDT1` report) and 0x4845 (16-byte `HDA1` advice), multibyte fields in
 * network byte order. Hermes records them next to its own send rate; nothing
 * here changes the bitrate or FEC yet.
 */
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace hdt {
  constexpr std::uint16_t feedback_type = 0x4844;
  constexpr std::uint16_t advice_type = 0x4845;
  constexpr std::size_t feedback_size = 64;
  constexpr std::size_t advice_size = 16;
  /// RTT fields read 65535 until the client has a measurement.
  constexpr std::uint16_t rtt_unknown = 0xFFFF;

  /** One receiver report: session totals since the client's stats timer started. */
  struct report_t {
    std::uint64_t client_ms;
    std::uint64_t datagrams;  ///< Video UDP datagrams received, before decryption or parsing.
    std::uint64_t bytes;  ///< Their UDP payload bytes, FEC and encryption prefix included.
    std::uint64_t frames_forwarded;  ///< Assembled frames handed to the video sink.
    std::uint64_t fec_repaired;  ///< Video packets reconstructed by FEC.
    std::uint64_t frames_lost;  ///< Frames the assembler declared lost.
    std::uint64_t late_packets;  ///< Packets that arrived after their frame was declared lost.
    std::uint16_t rtt_ms;
    std::uint16_t rtt_var_ms;
  };

  /** One bitrate suggestion. */
  struct advice_t {
    std::uint64_t client_ms;
    std::uint32_t kbps;
  };

  /** The change between two accepted reports. */
  struct interval_t {
    std::uint64_t ms;
    std::uint64_t datagrams;
    std::uint64_t bytes;
    std::uint64_t frames_forwarded;
    std::uint64_t fec_repaired;
    std::uint64_t frames_lost;
    std::uint64_t late_packets;
  };

  namespace detail {
    inline std::uint64_t be64(const unsigned char *p) {
      std::uint64_t value = 0;
      for (int i = 0; i < 8; ++i) {
        value = (value << 8) | p[i];
      }
      return value;
    }

    inline std::uint32_t be32(const unsigned char *p) {
      return (std::uint32_t {p[0]} << 24) | (std::uint32_t {p[1]} << 16) | (std::uint32_t {p[2]} << 8) | p[3];
    }

    inline std::uint16_t be16(const unsigned char *p) {
      return static_cast<std::uint16_t>((p[0] << 8) | p[1]);
    }
  }  // namespace detail

  /** Parse a report; anything but exactly 64 bytes starting with `HDT1` is refused. */
  inline std::optional<report_t> parse_report(std::string_view payload) {
    if (payload.size() != feedback_size || payload.substr(0, 4) != "HDT1") {
      return std::nullopt;
    }
    const auto *p = reinterpret_cast<const unsigned char *>(payload.data());
    return report_t {
      detail::be64(p + 4),
      detail::be64(p + 12),
      detail::be64(p + 20),
      detail::be64(p + 28),
      detail::be64(p + 36),
      detail::be64(p + 44),
      detail::be64(p + 52),
      detail::be16(p + 60),
      detail::be16(p + 62),
    };
  }

  /** Parse advice; anything but exactly 16 bytes starting with `HDA1` is refused. */
  inline std::optional<advice_t> parse_advice(std::string_view payload) {
    if (payload.size() != advice_size || payload.substr(0, 4) != "HDA1") {
      return std::nullopt;
    }
    const auto *p = reinterpret_cast<const unsigned char *>(payload.data());
    return advice_t {detail::be64(p + 4), detail::be32(p + 12)};
  }

  /**
   * Per-session receiver state, as the contract asks: the first report is the
   * baseline, later ones yield the change since the last accepted one, a
   * report not newer than it is stale, and one whose counters went backwards
   * is refused before anything is subtracted. Advice is tracked separately and
   * only newer advice replaces it.
   */
  class receiver_t {
  public:
    enum class verdict_e {
      baseline,  ///< First report of the session; nothing to compare yet.
      accepted,  ///< Newer report; interval() holds the change.
      stale,  ///< Not newer than the last accepted report; ignored.
      regressed,  ///< A counter went backwards; ignored.
    };

    struct result_t {
      verdict_e verdict;
      std::optional<interval_t> interval;
    };

    result_t accept(const report_t &report) {
      if (!last_) {
        last_ = report;
        return {verdict_e::baseline, std::nullopt};
      }
      const auto &last = *last_;
      if (report.client_ms <= last.client_ms) {
        return {verdict_e::stale, std::nullopt};
      }
      if (report.datagrams < last.datagrams || report.bytes < last.bytes ||
          report.frames_forwarded < last.frames_forwarded || report.fec_repaired < last.fec_repaired ||
          report.frames_lost < last.frames_lost || report.late_packets < last.late_packets) {
        return {verdict_e::regressed, std::nullopt};
      }
      const interval_t interval {
        report.client_ms - last.client_ms,
        report.datagrams - last.datagrams,
        report.bytes - last.bytes,
        report.frames_forwarded - last.frames_forwarded,
        report.fec_repaired - last.fec_repaired,
        report.frames_lost - last.frames_lost,
        report.late_packets - last.late_packets,
      };
      last_ = report;
      return {verdict_e::accepted, interval};
    }

    /** Take newer advice; returns false for duplicate or older advice. */
    bool accept(const advice_t &advice) {
      if (advice_ && advice.client_ms <= advice_->client_ms) {
        return false;
      }
      advice_ = advice;
      return true;
    }

    const std::optional<report_t> &last_report() const {
      return last_;
    }

    const std::optional<advice_t> &last_advice() const {
      return advice_;
    }

  private:
    std::optional<report_t> last_;
    std::optional<advice_t> advice_;
  };
}  // namespace hdt
