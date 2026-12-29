/**
 * @file src/packet_sessions.h
 * @brief Finds the session a queued packet belongs to, for as long as it exists.
 */
#pragma once

// standard includes
#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <utility>
#include <vector>

namespace stream {
  /**
   * @brief The sessions whose packets may be sent.
   *
   * All sessions share the packet queues, so a packet can still be queued when
   * its session is gone. It carries a key instead of a pointer. A key is never
   * used again, so an old packet cannot reach a newer session.
   */
  template<class Session>
  class packet_sessions_t {
    struct entry_t {
      Session *session;
      std::shared_mutex in_use;
    };

  public:
    /// Keeps remove() waiting while a packet is sent.
    class use_t {
    public:
      use_t() = default;

      explicit use_t(std::shared_ptr<entry_t> entry):
          _entry {std::move(entry)},
          _in_use {_entry->in_use} {
      }

      explicit operator bool() const {
        return get() != nullptr;
      }

      /// @return The session, or `nullptr` when it is gone.
      Session *get() const {
        return _entry ? _entry->session : nullptr;
      }

    private:
      std::shared_ptr<entry_t> _entry;
      std::shared_lock<std::shared_mutex> _in_use;
    };

    /// @return The key for this session's packets.
    void *add(Session &session) {
      auto entry = std::make_shared<entry_t>();
      entry->session = &session;

      std::lock_guard lg {_lock};
      auto *key = reinterpret_cast<void *>(++_last_key);
      _entries.emplace_back(key, std::move(entry));
      return key;
    }

    [[nodiscard]] use_t use(void *key) {
      std::shared_ptr<entry_t> entry;
      {
        std::lock_guard lg {_lock};
        if (const auto it = find(key); it != _entries.end()) {
          entry = it->second;
        }
      }
      return entry ? use_t {std::move(entry)} : use_t {};
    }

    /// Forget the session. Returns once no thread uses it for a packet.
    void remove(void *key) {
      std::shared_ptr<entry_t> entry;
      {
        std::lock_guard lg {_lock};
        const auto it = find(key);
        if (it == _entries.end()) {
          return;
        }
        entry = std::move(it->second);
        _entries.erase(it);
      }

      std::lock_guard wait {entry->in_use};
      entry->session = nullptr;
    }

  private:
    auto find(void *key) {
      return std::ranges::find(_entries, key, [](const auto &entry) {
        return entry.first;
      });
    }

    std::mutex _lock;
    std::uintptr_t _last_key {0};
    std::vector<std::pair<void *, std::shared_ptr<entry_t>>> _entries;
  };
}  // namespace stream
