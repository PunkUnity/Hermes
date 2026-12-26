/**
 * @file src/video_session_links.h
 * @brief State a stream session shares with its capture and encoding threads.
 */
#pragma once

// standard includes
#include <atomic>
#include <chrono>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>

namespace video {
  /**
   * @brief Adaptive bitrate: what a session shares with its encoding loop.
   *
   * Owned by the session. The control thread asks for a rate, the encoding
   * loop applies it and publishes what is in effect, and the broadcast
   * thread paces by that. The session's setup config is never written after
   * the session starts.
   */
  struct bitrate_link_t {
    /// Shortest time an encoder runs before a recommendation restarts it.
    /// Each restart costs a keyframe and the time to open a new encoder.
    static constexpr std::chrono::seconds RESTART_INTERVAL {2};

    /// The encoder bitrate the client's latest recommendation asks for, in
    /// kbps; 0 when none is pending. Latest-wins.
    std::atomic<int> requested_kbps {0};
    /// The encoder bitrate in effect, in kbps: the setup rate until an
    /// encoder opens at a recommended one.
    std::atomic<int> applied_kbps {0};
    /// Set by the sync encoding path, which cannot change the bitrate
    /// mid-session. Unset while the encoding loop is still starting, so an
    /// early recommendation waits for it instead of being dropped.
    std::atomic<bool> fixed_rate {false};
    /// When the encoding loop stopped an encoder to change its rate, until
    /// the first picture at the new one (encoding thread only).
    std::optional<std::chrono::steady_clock::time_point> restart_began;

    /**
     * @brief Ask the encoding loop for an encoder bitrate (control thread).
     *
     * The request always replaces the pending one, even when it is for the
     * rate in effect: the encoder may be reopening at another rate right now,
     * and only the encoding loop knows which one it ends up with (take).
     * @return Whether this is news, for logging: false when the same rate is
     *         already pending or in effect.
     */
    bool request(int kbps) {
      const int pending = requested_kbps.exchange(kbps, std::memory_order_acq_rel);
      return pending != kbps && kbps != applied_kbps.load(std::memory_order_acquire);
    }

    /**
     * @brief Take the pending request for an encoder (encoding thread).
     * @param current_kbps The rate the running encoder opened at.
     * @param ran_for How long ago the running encoder opened.
     * @return The rate to restart at, or 0 to keep encoding. A request stays
     *         pending while the encoder is younger than RESTART_INTERVAL; one
     *         for the current rate is dropped.
     */
    int take(int current_kbps, std::chrono::steady_clock::duration ran_for) {
      if (ran_for < RESTART_INTERVAL) {
        return 0;
      }
      const int requested = requested_kbps.exchange(0, std::memory_order_acq_rel);
      return requested == current_kbps ? 0 : requested;
    }
  };

  /**
   * @brief Cursor mode: what a session shares with the capture that serves it.
   *
   * Shared ownership: the capture thread of a display outlives the sessions
   * it serves, and reads this for every session it still holds.
   */
  struct cursor_link_t {
    /// Whether this session needs the cursor composited into video. Starts
    /// true; the cursor watcher drops it once the client is being sent the
    /// cursor state, and raises it again when the cursor channel fails.
    std::atomic<bool> burned_in {true};
    /// Whether another session on the same capture keeps the cursor in the
    /// video. This session's client must not draw a second one meanwhile.
    /// Written by the capture (update_cursor_in_video).
    std::atomic<bool> needed_by_others {false};

    /**
     * @brief Whether the client may draw the cursor now (control thread).
     *
     * A session that is only held back by others stops asking for the cursor
     * itself. Otherwise two sessions that start together would each wait for
     * the other one forever.
     * @param channel_live Whether the watcher has a channel on the captured
     *                     display. The caller keeps it from changing meanwhile.
     */
    bool client_may_draw(bool channel_live) {
      if (!channel_live) {
        return false;
      }
      if (!needed_by_others.load(std::memory_order_acquire)) {
        return true;
      }
      burned_in.store(false, std::memory_order_release);
      return false;
    }

    /// Record the display the capture opened for this session. Only capture
    /// paths that honour burned_in call this, so the watcher of a session on
    /// any other path never takes the cursor out of the video.
    void set_captured_display(const std::string &name) {
      std::lock_guard lock {mutex};
      captured_display = name;
    }

    /// The display the capture opened for this session; empty until then.
    std::string get_captured_display() const {
      std::lock_guard lock {mutex};
      return captured_display;
    }

  private:
    mutable std::mutex mutex;
    std::string captured_display;
  };

  /**
   * @brief Decide whether a capture composites the cursor, and tell its sessions.
   *
   * The cursor leaves the video only when every session draws it itself. A
   * session without a cursor link (a legacy client) or whose link still asks
   * for it keeps the cursor in the video for all of them; the others learn it
   * from needed_by_others.
   * @param display_cursor The host's global cursor setting.
   * @param sessions What the capture serves.
   * @param link_of The cursor link of one of them, or null.
   * @return Whether to composite the cursor.
   */
  template<typename Sessions, typename LinkOf>
  bool update_cursor_in_video(bool display_cursor, const Sessions &sessions, LinkOf link_of) {
    // Each burned_in is read once: a flag that changes in between must not
    // make a session look like its own neighbour.
    int needing = 0;
    const cursor_link_t *last_needing = nullptr;
    for (const auto &session : sessions) {
      const cursor_link_t *link = link_of(session);
      if (!link || link->burned_in.load(std::memory_order_acquire)) {
        ++needing;
        last_needing = link;
      }
    }
    for (const auto &session : sessions) {
      if (cursor_link_t *link = link_of(session)) {
        link->needed_by_others.store(needing > 1 || (needing == 1 && last_needing != link), std::memory_order_release);
      }
    }
    return display_cursor && (needing > 0 || std::empty(sessions));
  }
}  // namespace video
