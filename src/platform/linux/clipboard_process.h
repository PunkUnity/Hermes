/**
 * @file src/platform/linux/clipboard_process.h
 * @brief Clipboard helper pipes with isolated descriptor ownership.
 */
#pragma once

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <optional>
#include <poll.h>
#include <pthread.h>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#include "bounded_command.h"

namespace platf::clipboard {
  class pipe_t {
  public:
    // Resolve the executable in the parent. After fork, the child uses only
    // async-signal-safe operations before execv, even in a multithreaded host.
    //
    // The program that owns the clipboard writes the data itself. One that hangs
    // must not hold up the server that asks, so everything here ends within
    // `timeout`, and a helper that takes longer is killed.
    pipe_t(const char *executable, const char *const arguments[], bool writing, std::chrono::milliseconds timeout = std::chrono::seconds {2}):
        deadline {std::chrono::steady_clock::now() + timeout} {
      const long max_fd = sysconf(_SC_OPEN_MAX);
      if (max_fd < 0) {
        return;
      }
      int descriptors[2];
      if (pipe2(descriptors, O_CLOEXEC) != 0) {
        return;
      }
      // Keep the pipe out of stdin/stdout/stderr, including when one of the
      // standard descriptors was closed before Hermes started.
      for (int &fd : descriptors) {
        if (fd < 3) {
          const int replacement = fcntl(fd, F_DUPFD_CLOEXEC, 3);
          if (replacement < 0) {
            close(descriptors[0]);
            close(descriptors[1]);
            return;
          }
          close(fd);
          fd = replacement;
        }
      }

      // The app reaper would otherwise take the helper's exit status first.
      reap_lock = std::shared_lock {bounded_command::reap_mutex()};
      child = fork();
      if (child == 0) {
        const int source = descriptors[writing ? 0 : 1];
        const int target = writing ? STDIN_FILENO : STDOUT_FILENO;
        if (dup2(source, target) < 0) {
          _exit(127);
        }
        // popen() only closes its own pipes. wl-copy and xclip daemonize,
        // which otherwise leaves every inherited stream socket alive (#71).
        // Close in the child, so concurrent socket creation in the parent
        // cannot escape a snapshot of its descriptor table.
#ifdef SYS_close_range
        if (syscall(SYS_close_range, 3U, ~0U, 0U) != 0)
#endif
        {
          for (long fd = 3; fd < max_fd; ++fd) {
            close(static_cast<int>(fd));
          }
        }
        execv(executable, const_cast<char *const *>(arguments));
        _exit(127);
      }

      close(descriptors[writing ? 0 : 1]);
      const int parent_fd = descriptors[writing ? 1 : 0];
      if (child < 0) {
        close(parent_fd);
        return;
      }
      stream = fdopen(parent_fd, writing ? "w" : "r");
      if (!stream) {
        close(parent_fd);
        finish();
      }
    }

    pipe_t(const pipe_t &) = delete;
    pipe_t &operator=(const pipe_t &) = delete;

    ~pipe_t() {
      finish();
    }

    FILE *get() const {
      return stream;
    }

    bool finish() {
      const int close_status = stream ? fclose(stream) : 0;
      stream = nullptr;
      if (child < 0) {
        return false;
      }
      int status = 0;
      pid_t result = reap(status, deadline);
      if (result == 0) {
        kill(child, SIGKILL);
        // Not without a limit either: SIGKILL waits for a task that is stuck in
        // the kernel. The ordinary child reaper collects a late exit.
        reap(status, std::chrono::steady_clock::now() + std::chrono::milliseconds {100});
      }
      child = -1;
      reap_lock.unlock();
      return close_status == 0 && result > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    /** @return Everything the helper wrote, or nothing when it failed, took too long or wrote more than `limit` bytes. */
    std::optional<std::string> read(std::size_t limit) {
      std::string content;
      char buffer[4096];
      while (stream && ready(POLLIN)) {
        const ssize_t got = ::read(fileno(stream), buffer, sizeof(buffer));
        if (got == 0) {
          return finish() ? std::optional {std::move(content)} : std::nullopt;
        }
        if (got < 0 && errno == EINTR) {
          continue;
        }
        if (got < 0 || content.size() + static_cast<std::size_t>(got) > limit) {
          break;
        }
        content.append(buffer, static_cast<std::size_t>(got));
      }
      return std::nullopt;
    }

    bool write(std::string_view content) {
      if (!stream) {
        return false;
      }
      // A missing/crashing helper must not terminate Hermes with SIGPIPE.
      sigset_t mask;
      sigemptyset(&mask);
      sigaddset(&mask, SIGPIPE);
      sigset_t previous_mask;
      if (pthread_sigmask(SIG_BLOCK, &mask, &previous_mask) != 0) {
        return false;
      }
      sigset_t pending;
      const bool had_pending_sigpipe = sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 1;
      const int fd = fileno(stream);
      fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
      while (!content.empty() && ready(POLLOUT)) {
        const ssize_t put = ::write(fd, content.data(), content.size());
        if (put >= 0) {
          content.remove_prefix(static_cast<std::size_t>(put));
        } else if (errno != EINTR && errno != EAGAIN) {
          break;
        }
      }
      const bool wrote_all = content.empty();
      const bool closed = finish();
      if (!had_pending_sigpipe) {
        const timespec no_wait {};
        while (sigtimedwait(&mask, nullptr, &no_wait) < 0 && errno == EINTR) {}
      }
      pthread_sigmask(SIG_SETMASK, &previous_mask, nullptr);
      return wrote_all && closed;
    }

  private:
    /** @return false once the deadline has passed. */
    bool ready(short events) const {
      pollfd descriptor {fileno(stream), events, 0};
      int result;
      do {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (left <= 0) {
          return false;
        }
        result = poll(&descriptor, 1, static_cast<int>(left));
      } while (result == 0 || (result < 0 && errno == EINTR));
      return result > 0;
    }

    /** @return What waitpid() returned, or 0 when the child still ran at `until`. */
    pid_t reap(int &status, std::chrono::steady_clock::time_point until) const {
      while (true) {
        const pid_t result = waitpid(child, &status, WNOHANG);
        if (result > 0 || (result < 0 && errno != EINTR)) {
          return result;
        }
        if (std::chrono::steady_clock::now() >= until) {
          return 0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds {1});
      }
    }

    std::chrono::steady_clock::time_point deadline;
    FILE *stream = nullptr;
    pid_t child = -1;
    std::shared_lock<std::shared_mutex> reap_lock;
  };
}  // namespace platf::clipboard
