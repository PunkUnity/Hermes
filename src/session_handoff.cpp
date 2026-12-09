/**
 * @file src/session_handoff.cpp
 * @brief Definitions for the pre-login handoff notice.
 */
// standard includes
#include <algorithm>
#include <atomic>
#include <mutex>

// local includes
#include "session_handoff.h"

namespace session_handoff {

  namespace {

    std::atomic_bool before_login_v {false};

    std::mutex probe_mutex;
    std::function<std::optional<bool>()> graphical_session_probe;

  }  // namespace

  bool started_before_login(bool in_login_session, bool window_system_attached, std::optional<bool> graphical_session_at_start) {
    return !in_login_session && !window_system_attached && graphical_session_at_start == std::optional<bool> {false};
  }

  bool is_login_handoff(bool started_before_login, bool shutting_down, std::optional<bool> graphical_session_now) {
    // Only a "yes" from logind: a Hermes that cannot tell must not make its
    // clients wait for a session that may never come.
    return started_before_login && shutting_down && graphical_session_now == std::optional<bool> {true};
  }

  payload_t encode(reason_e reason, std::chrono::seconds window) {
    const auto seconds = static_cast<std::uint16_t>(std::clamp<std::chrono::seconds::rep>(window.count(), 0, 0xFFFF));
    return {
      protocol_version,
      static_cast<std::uint8_t>(reason),
      static_cast<std::uint8_t>(seconds & 0xFF),
      static_cast<std::uint8_t>(seconds >> 8),
    };
  }

  void init(bool before_login, std::function<std::optional<bool>()> graphical_session_present) {
    std::lock_guard lock {probe_mutex};
    graphical_session_probe = std::move(graphical_session_present);
    before_login_v.store(before_login, std::memory_order_release);
  }

  bool login_handoff_now(bool shutting_down) {
    const bool before_login = before_login_v.load(std::memory_order_acquire);
    if (!before_login || !shutting_down) {
      return false;
    }
    std::optional<bool> now;
    {
      std::lock_guard lock {probe_mutex};
      if (graphical_session_probe) {
        now = graphical_session_probe();
      }
    }
    return is_login_handoff(before_login, shutting_down, now);
  }

}  // namespace session_handoff
