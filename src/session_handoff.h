/**
 * @file src/session_handoff.h
 * @brief Tell clients when a pre-login Hermes stops because a user session is
 *        taking over, so they reconnect instead of ending the stream.
 *
 * A Hermes that streams the login screen can be stopped the moment somebody
 * logs in, for example by a separate pre-login unit that conflicts with the
 * hermes.service of the graphical session. Its clients see the stream end as
 * if the application had been closed, while a second Hermes is starting in
 * the session a few seconds later. Before the usual termination message, this
 * Hermes sends a control-stream message of its own that says so; a client that
 * knows it reconnects, any other client ignores an unknown message type and
 * sees the stream end exactly as before.
 *
 * The message is control type 0x4800, encrypted like every other control
 * message, with a four-byte payload:
 *
 *   byte 0     version, 1
 *   byte 1     reason, 1: a logged-in session is taking over from this
 *              pre-login host
 *   bytes 2-3  little-endian seconds a client should keep trying to reach
 *              the host again before giving up
 *
 * It is sent at most once per session, immediately followed by the graceful
 * termination (0x80030023) on the same reliable channel.
 */
#pragma once

// standard includes
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

namespace session_handoff {

  /** Control stream message type (Hermes protocol extension). */
  inline constexpr std::uint16_t control_message_type = 0x4800;

  inline constexpr std::uint8_t protocol_version = 1;

  enum class reason_e : std::uint8_t {
    login = 1,  ///< A logged-in session is taking over from this pre-login host.
  };

  /**
   * How long clients are told to keep trying. The Hermes of the session probes
   * its encoders before it listens, which takes a few seconds on most hosts and
   * longer on some; this is generous on purpose, a client can stop sooner.
   */
  inline constexpr std::chrono::seconds reconnect_window {45};

  using payload_t = std::array<std::uint8_t, 4>;

  /**
   * @brief Whether this process is a Hermes that started with nobody logged in.
   *
   * A service of the user manager (not run from a terminal or over SSH), with
   * no display server, at a moment logind had no graphical session for this
   * user. A Hermes under gamescope-session also has no display server, but its
   * session already exists when it starts.
   *
   * @param in_login_session Hermes runs inside a login session of its own.
   * @param window_system_attached Hermes talks to a Wayland or X11 display server.
   * @param graphical_session_at_start logind's answer at startup; std::nullopt
   *        when it could not be asked, which never counts as "before login".
   */
  bool started_before_login(bool in_login_session, bool window_system_attached, std::optional<bool> graphical_session_at_start);

  /**
   * @brief Whether a shutdown is a handoff to a session that just logged in.
   *
   * @param started_before_login See started_before_login().
   * @param shutting_down Hermes itself is stopping, not just one stream.
   * @param graphical_session_now logind's answer now.
   */
  bool is_login_handoff(bool started_before_login, bool shutting_down, std::optional<bool> graphical_session_now);

  /** @brief The message payload for @p reason and @p window, clamped to 16 bits of seconds. */
  payload_t encode(reason_e reason, std::chrono::seconds window);

  /**
   * @brief Remember, at startup, whether this Hermes started before login and
   *        how to ask logind later.
   *
   * @param before_login started_before_login() for this process.
   * @param graphical_session_present Asked again when Hermes stops; may be empty.
   */
  void init(bool before_login, std::function<std::optional<bool>()> graphical_session_present);

  /**
   * @brief Decide, as the streams are being ended, whether to send the notice.
   *
   * Call from a normal thread, not a signal handler: it may ask logind.
   *
   * @param shutting_down Hermes itself is stopping.
   */
  bool login_handoff_now(bool shutting_down);

}  // namespace session_handoff
