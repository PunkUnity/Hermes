/**
 * @file tests/unit/platform/test_bounded_command.cpp
 * @brief Test that a bounded command keeps its reply while Hermes reaps children.
 */
#include "../../tests_common.h"

#include <src/platform/linux/bounded_command.h>
#include <src/process.h>

#include <atomic>
#include <string>
#include <thread>

using namespace std::chrono_literals;

TEST(BoundedCommand, KeepsItsReplyWhileTheAppReaperRuns) {
  // proc_t::running() reaps every child with waitpid(-1), and it is called
  // from client requests and the stream loop. When that took a command's
  // exit status first, a complete kscreen-doctor reply was thrown away:
  // KWin had the virtual output enabled while Hermes logged that it could
  // not resolve its geometry. Without the fix, 2 to 10 of these 50 runs
  // lost their reply.
  std::atomic<bool> stop {false};
  std::thread reaper([&stop]() {
    while (!stop) {
      proc::proc.running();
      std::this_thread::sleep_for(1ms);
    }
  });

  int lost = 0;
  for (int i = 0; i < 50; ++i) {
    const auto reply = platf::bounded_command::output("printf 'reply'", 2s, nullptr);
    if (!reply || *reply != "reply") {
      ++lost;
    }
  }
  stop = true;
  reaper.join();

  EXPECT_EQ(lost, 0);
}

TEST(RunAndWait, KeepsItsExitCodeWhileTheAppReaperRuns) {
  std::atomic<bool> stop {false};
  std::thread reaper([&stop]() {
    while (!stop) {
      proc::proc.running();
    }
  });

  int lost = 0;
  boost::filesystem::path working_dir;
  for (int i = 0; i < 100; ++i) {
    std::error_code ec;
    if (proc::run_and_wait(false, "sh -c \"exit 3\"", working_dir, boost::this_process::environment(), nullptr, ec) != 3 || ec) {
      ++lost;
    }
  }
  stop = true;
  reaper.join();

  EXPECT_EQ(lost, 0);
}

TEST(RunAndWait, PassesAScriptOnAsOneArgument) {
  const std::string script = R"SH(set -eu
if [ "$(printf 'two  words')" = "two  words" ]; then
  exit 7
fi)SH";
  std::error_code ec;
  boost::filesystem::path working_dir;
  EXPECT_EQ(proc::run_and_wait("sh", {"-c", script}, working_dir, boost::this_process::environment(), ec), 7);
  EXPECT_FALSE(ec);

  EXPECT_EQ(proc::run_and_wait("hermes-no-such-program", {"-c", script}, working_dir, boost::this_process::environment(), ec), -1);
  EXPECT_TRUE(ec);
}

TEST(RunAndWait, RunsACommandAfterOneThatCouldNotStart) {
  // One launch uses the same error code for all of its prep commands.
  std::error_code ec;
  boost::filesystem::path working_dir;
  const auto environment = boost::this_process::environment();
  EXPECT_EQ(proc::run_and_wait(false, "/etc/passwd", working_dir, environment, nullptr, ec), -1);
  EXPECT_EQ(ec, std::errc::permission_denied);
  EXPECT_EQ(proc::run_and_wait(false, "sh -c \"exit 3\"", working_dir, environment, nullptr, ec), 3);
  EXPECT_FALSE(ec);
}

TEST(RunAndWait, DoesNotKeepOtherChildrenFromBeingReaped) {
  // A pause command may run for as long as the app does.
  std::thread waiting([]() {
    std::error_code ec;
    boost::filesystem::path working_dir;
    EXPECT_EQ(proc::run_and_wait(false, "sleep 1", working_dir, boost::this_process::environment(), nullptr, ec), 0);
  });
  std::this_thread::sleep_for(200ms);

  const pid_t stray = ::fork();
  if (stray == 0) {
    ::_exit(0);
  }
  std::this_thread::sleep_for(200ms);
  proc::proc.running();
  EXPECT_EQ(::kill(stray, 0), -1);
  waiting.join();
}

TEST(RunAndWait, SaysWhenTheCommandDoesNotStart) {
  std::error_code ec;
  boost::filesystem::path working_dir;
  EXPECT_NE(proc::run_and_wait(false, "/nonexistent/hermes-command", working_dir, boost::this_process::environment(), nullptr, ec), 0);
  EXPECT_TRUE(ec);
}

TEST(WorkingDirectory, OfACommandWithOtherBackslashesIsLeftOpen) {
  const auto env = proc::proc.get_env();
  for (const std::string command : {R"(/bin/sh -c "echo \$HOME >> /tmp/log")", R"(/usr/bin/find . -exec ls {} \;)", R"(/bin/sed 's/\.//')", R"(/bin/echo trailing \)"}) {
    EXPECT_NO_THROW(EXPECT_TRUE(proc::find_working_directory(command, env).empty())) << command;
  }
  EXPECT_EQ(proc::find_working_directory("/bin/sh -c \"true\"", env), "/bin");
}

TEST(BoundedCommand, AFailedCommandStillFails) {
  EXPECT_FALSE(platf::bounded_command::output("printf 'partial'; exit 7", 2s, nullptr));
}
