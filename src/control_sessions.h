/**
 * @file src/control_sessions.h
 * @brief The sessions the control thread serves.
 */
#pragma once

// standard includes
#include <vector>

namespace stream {
  /**
   * @brief The sessions the control thread serves, until that thread ends.
   *
   * Only the control thread lets a session go. One that is added after it has
   * ended would be waited for forever. Access needs the lock around the list.
   */
  template<class Session>
  class control_sessions_t: public std::vector<Session *> {
  public:
    /// @return `false` when the control thread has ended and cannot serve the session.
    [[nodiscard]] bool add(Session &session) {
      if (_closed) {
        return false;
      }
      this->push_back(&session);
      return true;
    }

    /// @return The sessions that were left. The list is empty and takes no more.
    std::vector<Session *> close() {
      _closed = true;
      std::vector<Session *> left;
      this->swap(left);
      return left;
    }

  private:
    bool _closed {false};
  };
}  // namespace stream
