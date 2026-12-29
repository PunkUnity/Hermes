/**
 * @file src/platform/linux/instance_lock.h
 * @brief Keeps a second Hermes from starting on the ports of a running one.
 */
#pragma once

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <string>
#include <sys/file.h>
#include <thread>
#include <unistd.h>

namespace platf::instance_lock {
  /** This user's runtime directory, also for a Hermes started without the session's environment. */
  inline std::filesystem::path runtime_directory() {
    const char *directory = std::getenv("XDG_RUNTIME_DIR");
    if (directory && *directory) {
      return directory;
    }
    return std::filesystem::path {"/run/user"} / std::to_string(::getuid());
  }

  /**
   * @brief Claim the ports that start at @p port for this process.
   *
   * There is one lock for each base port, so a Hermes on another port isn't
   * stopped. It still shares the log, the detached sessions, the virtual displays
   * and the local API token with this one. The lock stays until the process ends
   * or re-executes itself, and applications don't inherit it.
   * @param wait How long a Hermes that is just ending has to let go of the lock.
   * @return false when another Hermes holds it. Where no lock can be made the
   *         answer is true, and the ports decide later.
   */
  inline bool acquire(const std::filesystem::path &runtime_directory, std::uint16_t port, std::chrono::milliseconds wait) {
    std::error_code ec;
    std::filesystem::create_directory(runtime_directory / "hermes", ec);
    const auto path = runtime_directory / "hermes" / ("instance-" + std::to_string(port) + ".lock");
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
      return true;
    }

    const auto deadline = std::chrono::steady_clock::now() + wait;
    while (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
      if (errno == EINTR) {
        continue;
      }
      if (errno != EWOULDBLOCK) {
        ::close(fd);
        return true;
      }
      if (std::chrono::steady_clock::now() >= deadline) {
        ::close(fd);
        return false;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds {50});
    }
    return true;  // The descriptor stays open: closing it would give the lock up.
  }
}  // namespace platf::instance_lock
