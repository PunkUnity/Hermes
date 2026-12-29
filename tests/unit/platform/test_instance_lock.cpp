/**
 * @file tests/unit/platform/test_instance_lock.cpp
 * @brief A second Hermes on the ports of a running one is refused.
 */
#include "../../tests_common.h"

#include <chrono>
#include <csignal>
#include <filesystem>
#include <src/platform/linux/instance_lock.h>
#include <sys/wait.h>

using namespace std::literals;

namespace {
  class InstanceLockTest: public ::testing::Test {
  protected:
    void SetUp() override {
      char name[] = "/tmp/hermes-instance-lock-XXXXXX";
      ASSERT_NE(::mkdtemp(name), nullptr);
      directory = name;
    }

    void TearDown() override {
      std::filesystem::remove_all(directory);
    }

    std::filesystem::path directory;
  };

  /** Another Hermes that holds the lock of a port until it is stopped. */
  class other_hermes_t {
  public:
    other_hermes_t(const std::filesystem::path &directory, std::uint16_t port, std::chrono::milliseconds lifetime = 1min) {
      int started[2];
      if (::pipe(started) != 0) {
        return;
      }
      child = ::fork();
      if (child == 0) {
        const char held = platf::instance_lock::acquire(directory, port, 0ms) ? 1 : 0;
        [[maybe_unused]] const auto put = ::write(started[1], &held, 1);
        ::usleep(static_cast<useconds_t>(std::chrono::microseconds {lifetime}.count()));
        ::_exit(0);
      }
      ::close(started[1]);
      char held = 0;
      running = ::read(started[0], &held, 1) == 1 && held == 1;
      ::close(started[0]);
    }

    ~other_hermes_t() {
      stop();
    }

    void stop() {
      if (child > 0) {
        ::kill(child, SIGKILL);
        ::waitpid(child, nullptr, 0);
        child = -1;
      }
    }

    bool running = false;

  private:
    pid_t child = -1;
  };
}  // namespace

TEST_F(InstanceLockTest, ASecondHermesOnTheSamePortIsRefused) {
  other_hermes_t other {directory, 47989};
  ASSERT_TRUE(other.running);
  EXPECT_FALSE(platf::instance_lock::acquire(directory, 47989, 0ms));
}

TEST_F(InstanceLockTest, AnotherPortIsFree) {
  other_hermes_t other {directory, 47989};
  ASSERT_TRUE(other.running);
  EXPECT_TRUE(platf::instance_lock::acquire(directory, 48989, 0ms));
}

TEST_F(InstanceLockTest, AKilledHermesLeavesNoLockBehind) {
  other_hermes_t other {directory, 47989};
  ASSERT_TRUE(other.running);
  other.stop();
  EXPECT_TRUE(platf::instance_lock::acquire(directory, 47989, 0ms));
}

TEST_F(InstanceLockTest, AHermesThatIsJustEndingIsWaitedFor) {
  other_hermes_t other {directory, 47989, 200ms};
  ASSERT_TRUE(other.running);
  EXPECT_TRUE(platf::instance_lock::acquire(directory, 47989, 10s));
}

TEST_F(InstanceLockTest, AReplacedProcessDoesNotInheritTheLock) {
  // What a restart does: the same process runs Hermes again.
  int replaced[2];
  ASSERT_EQ(::pipe2(replaced, O_CLOEXEC), 0);
  const pid_t child = ::fork();
  if (child == 0) {
    const char held = platf::instance_lock::acquire(directory, 47989, 0ms) ? 1 : 0;
    [[maybe_unused]] const auto put = ::write(replaced[1], &held, 1);
    ::execl("/bin/sleep", "sleep", "60", nullptr);
    ::_exit(1);
  }
  ::close(replaced[1]);
  ASSERT_GT(child, 0);
  char held = 0;
  EXPECT_EQ(::read(replaced[0], &held, 1), 1);
  EXPECT_EQ(held, 1);
  EXPECT_EQ(::read(replaced[0], &held, 1), 0);  // Closed by the exec.
  ::close(replaced[0]);
  // The exec closes the pipe and the lock one after the other.
  EXPECT_TRUE(platf::instance_lock::acquire(directory, 47989, 5s));
  EXPECT_EQ(::kill(child, 0), 0);
  EXPECT_EQ(::waitpid(child, nullptr, WNOHANG), 0) << "the replaced process ended";
  ::kill(child, SIGKILL);
  ::waitpid(child, nullptr, 0);
}

TEST_F(InstanceLockTest, WithoutARuntimeDirectoryHermesStarts) {
  EXPECT_TRUE(platf::instance_lock::acquire(directory / "missing", 47989, 0ms));
}
