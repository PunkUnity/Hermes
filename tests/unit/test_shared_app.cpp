/**
 * @file tests/unit/test_shared_app.cpp
 * @brief One thread ends the shared app, whoever notices or asks.
 */
#include "../tests_common.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <src/config.h>
#include <src/process.h>
#include <src/rtsp.h>
#include <string>
#include <sys/prctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace proc {
  extern std::chrono::milliseconds shared_app_wait;
  extern std::chrono::milliseconds tell_streams_wait;
  void seed_shared_app_for_test(const ctx_t &app, const std::string &command, std::optional<bool> previous_started = std::nullopt);
  void begin_launch_for_test();
}  // namespace proc

namespace {
  namespace fs = std::filesystem;
  using namespace std::chrono_literals;

  class SharedApp: public ::testing::Test {
  protected:
    void SetUp() override {
      // What an app leaves behind is reaped here. In a container without an
      // init it would stay a zombie, which counts as running.
      ASSERT_EQ(::prctl(PR_GET_CHILD_SUBREAPER, &was_subreaper), 0);
      ASSERT_EQ(::prctl(PR_SET_CHILD_SUBREAPER, 1), 0);
      fs::create_directories(directory);
      std::ofstream {directory / "apps.json"} << R"({"version": 7, "env": {}, "apps": []})";
      config::stream.file_apps = (directory / "apps.json").string();
    }

    void TearDown() override {
      proc::shared_app_wait = saved_wait;
      proc::tell_streams_wait = saved_tell_wait;
      proc::proc.terminate();
      EXPECT_TRUE(proc::proc.wait_until_settled(5s));
      config::stream.file_apps = saved_file;
      fs::remove_all(directory);
      ::prctl(PR_SET_CHILD_SUBREAPER, was_subreaper);
    }

    // An app whose undo command writes its status to a file and then takes a while.
    proc::ctx_t app_with_undo() const {
      proc::ctx_t app {};
      app.id = "4711";
      app.uuid = "shared-app-test";
      app.name = "Shared app test";
      app.exit_timeout = 1s;
      app.prep_cmds.emplace_back("", "sh -c \"echo $HERMES_APP_STATUS $APOLLO_APP_STATUS >> " + (directory / "undo").string() + "; sleep 0.5\"", false);
      return app;
    }

    std::vector<std::string> undone() const {
      std::ifstream file {directory / "undo"};
      std::vector<std::string> lines;
      for (std::string line; std::getline(file, line);) {
        lines.push_back(line);
      }
      return lines;
    }

    static bool eventually(const std::function<bool()> &condition) {
      const auto deadline = std::chrono::steady_clock::now() + 5s;
      while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) {
          return false;
        }
        std::this_thread::sleep_for(5ms);
      }
      return true;
    }

    int was_subreaper = 0;
    const std::string saved_file = config::stream.file_apps;
    const std::chrono::milliseconds saved_wait = proc::shared_app_wait;
    const std::chrono::milliseconds saved_tell_wait = proc::tell_streams_wait;
    const fs::path directory = fs::temp_directory_path() / ("hermes-shared-app-" + std::to_string(::getpid()));
  };
}  // namespace

TEST_F(SharedApp, IsCleanedUpOnceWhenItEndsByItself) {
  proc::seed_shared_app_for_test(app_with_undo(), "true");

  std::atomic_bool stop {false};
  std::vector<std::thread> callers;
  for (int i = 0; i < 4; ++i) {
    callers.emplace_back([&stop, i]() {
      while (!stop) {
        if (i == 0) {
          proc::proc.terminate();
        } else {
          proc::proc.running();
        }
        std::this_thread::sleep_for(1ms);
      }
    });
  }
  const bool ended = eventually([this]() {
    return !undone().empty() && proc::proc.wait_until_settled(0ms);
  });
  stop = true;
  for (auto &caller : callers) {
    caller.join();
  }

  EXPECT_TRUE(ended);
  EXPECT_EQ(undone(), std::vector<std::string> {"TERMINATING TERMINATING"});
}

TEST_F(SharedApp, NobodyWaitsForTheThreadThatEndsIt) {
  proc::seed_shared_app_for_test(app_with_undo(), "sleep 30");
  EXPECT_EQ(proc::proc.running(), 4711);
  EXPECT_EQ(proc::proc.get_running_app_uuid(), "shared-app-test");

  std::thread closer {[]() {
    proc::proc.terminate();
  }};
  const bool cleaning = eventually([this]() {
    return !undone().empty();
  });

  // The undo command runs now.
  const auto start = std::chrono::steady_clock::now();
  EXPECT_EQ(proc::proc.running(), 0);
  proc::proc.terminate();
  const bool settled = proc::proc.wait_until_settled(0ms);
  EXPECT_LT(std::chrono::steady_clock::now() - start, 300ms);
  EXPECT_FALSE(settled);

  EXPECT_TRUE(cleaning);
  EXPECT_TRUE(proc::proc.wait_until_settled(5s));
  EXPECT_TRUE(proc::proc.get_running_app_uuid().empty());
  closer.join();
  EXPECT_EQ(undone().size(), 1u);
}

TEST_F(SharedApp, TheControlThreadDoesNotCleanUpAfterIt) {
  auto app = app_with_undo();
  app.prep_cmds.clear();
  app.prep_cmds.emplace_back("", "sh -c \"while [ ! -e " + (directory / "release").string() + " ]; do sleep 0.01; done; echo done >> " + (directory / "undo").string() + "\"", false);

  for (std::size_t run = 1; run <= 2; ++run) {
    fs::remove(directory / "release");
    proc::seed_shared_app_for_test(app, "true");

    // The streams end while the undo command runs.
    EXPECT_TRUE(eventually([]() {
      return !proc::proc.any_running();
    }));
    EXPECT_FALSE(proc::proc.wait_until_settled(0ms));
    EXPECT_FALSE(proc::proc.any_running());
    EXPECT_EQ(undone().size(), run - 1);

    std::ofstream {directory / "release"};
    EXPECT_TRUE(proc::proc.wait_until_settled(5s));
    EXPECT_FALSE(proc::proc.any_running());
    EXPECT_EQ(undone().size(), run);
  }
}

TEST_F(SharedApp, TheNextAppWaitsUntilTheStreamsKnow) {
  auto app = app_with_undo();
  app.prep_cmds.clear();
  const auto cleanup_claimed = []() {
    return proc::proc.any_running() && !proc::proc.wait_until_settled(0ms);
  };

  proc::tell_streams_wait = 30s;
  proc::seed_shared_app_for_test(app, "true");
  EXPECT_TRUE(eventually(cleanup_claimed));
  EXPECT_FALSE(proc::proc.wait_until_settled(100ms));
  EXPECT_TRUE(eventually([]() {
    return !proc::proc.any_running();
  }));
  EXPECT_TRUE(proc::proc.wait_until_settled(5s));

  // Nobody asks: the next app doesn't wait for long.
  proc::tell_streams_wait = 1s;
  proc::seed_shared_app_for_test(app, "true");
  EXPECT_TRUE(eventually(cleanup_claimed));
  EXPECT_TRUE(proc::proc.wait_until_settled(5s));
}

TEST_F(SharedApp, IsNotPausedOnceItEndedByItself) {
  auto app = app_with_undo();
  app.exit_timeout = 10s;
  app.state_cmds.emplace_back("", "touch " + (directory / "paused").string(), false);

  // The app ends, but leaves a process behind that ignores the request to close.
  const auto ready = (directory / "ready").string();
  const auto release = (directory / "release").string();
  proc::seed_shared_app_for_test(app, "sh -c \"(trap '' TERM; touch " + ready + "; while [ ! -e " + release + " ]; do sleep 0.01; done) & while [ ! -e " + ready + " ]; do sleep 0.01; done\"");
  ASSERT_TRUE(eventually([&ready]() {
    return fs::exists(ready) && proc::proc.any_running() && !proc::proc.wait_until_settled(0ms);
  }));
  EXPECT_EQ(proc::proc.running(), 4711);
  proc::proc.pause();
  std::ofstream {release};
  EXPECT_TRUE(proc::proc.wait_until_settled(5s));
  std::this_thread::sleep_for(100ms);
  EXPECT_FALSE(fs::exists(directory / "paused"));

  // A client that quits the app ends the last stream first, which still pauses it.
  proc::seed_shared_app_for_test(app, "sleep 30");
  EXPECT_TRUE(proc::proc.quit_launch(proc::proc.current_launch(), []() {
    proc::proc.pause();
  }));
  EXPECT_TRUE(eventually([this]() {
    return fs::exists(directory / "paused");
  }));
}

TEST_F(SharedApp, AReloadLeavesTheListsOthersReadAlone) {
  std::ofstream {directory / "apps.json"} << R"({"version": 7, "env": {}, "apps": [{"name": "First", "uuid": "first"}]})";
  proc::refresh(config::stream.file_apps);
  const auto &before = proc::proc.get_apps();
  const auto *first = &before.front();
  ASSERT_EQ(first->name, "First");

  std::ofstream {directory / "apps.json"} << R"({"version": 7, "env": {}, "apps": [{"name": "Second", "uuid": "second"}]})";
  proc::refresh(config::stream.file_apps);
  EXPECT_EQ(first->name, "First");
  EXPECT_EQ(proc::proc.get_apps().front().name, "Second");
}

TEST_F(SharedApp, ACloseThatWaitedForOneLaunchLeavesTheNextAppAlone) {
  for (const bool started : {true, false}) {
    proc::begin_launch_for_test();
    const auto launch = proc::proc.current_launch();
    std::atomic_bool closed {false};
    std::thread closer {[&closed, launch]() {
      closed = proc::proc.terminate_launch(launch);
    }};
    std::this_thread::sleep_for(100ms);

    // The first app has started or failed, and one with the same id follows.
    proc::seed_shared_app_for_test(app_with_undo(), "sleep 30", started);
    closer.join();
    EXPECT_TRUE(closed) << started;
    EXPECT_EQ(proc::proc.running(), 4711) << started;
    EXPECT_TRUE(undone().empty()) << started;
    // A failed launch uses up its number.
    EXPECT_EQ(proc::proc.current_launch(), launch + (started ? 1 : 2)) << started;

    proc::proc.terminate();
    fs::remove(directory / "undo");
  }
}

TEST_F(SharedApp, ACancelThatWaitedForOneLaunchLeavesTheNextStreamsAlone) {
  proc::begin_launch_for_test();
  const auto launch = proc::proc.current_launch();
  std::atomic_bool streams_ended {false};
  std::thread canceller {[&streams_ended, launch]() {
    EXPECT_TRUE(proc::proc.quit_launch(launch, [&streams_ended]() {
      streams_ended = true;
    }));
  }};
  std::this_thread::sleep_for(100ms);

  proc::seed_shared_app_for_test(app_with_undo(), "sleep 30", true);
  canceller.join();
  EXPECT_FALSE(streams_ended);
  EXPECT_EQ(proc::proc.running(), 4711);
  EXPECT_TRUE(undone().empty());
}

TEST_F(SharedApp, ACancelOwnsTheAppWhileItsStreamsEnd) {
  proc::seed_shared_app_for_test(app_with_undo(), "sleep 30");
  bool streams_ended = false;
  EXPECT_TRUE(proc::proc.quit_launch(proc::proc.current_launch(), [&]() {
    streams_ended = true;
    // The app still counts as running, but no launch can begin.
    EXPECT_EQ(proc::proc.running(), 4711);
    EXPECT_FALSE(proc::proc.wait_until_settled(0ms));
    EXPECT_TRUE(undone().empty());
  }));
  EXPECT_TRUE(streams_ended);
  EXPECT_EQ(proc::proc.running(), 0);
  EXPECT_TRUE(proc::proc.wait_until_settled(0ms));
  EXPECT_EQ(undone().size(), 1u);
}

TEST_F(SharedApp, ACloseDuringALaunchEndsTheAppOnceItRuns) {
  proc::begin_launch_for_test();
  std::atomic_bool returned {false};
  std::thread closer {[&returned]() {
    EXPECT_TRUE(proc::proc.terminate());
    returned = true;
  }};
  std::this_thread::sleep_for(200ms);
  EXPECT_FALSE(returned);

  proc::seed_shared_app_for_test(app_with_undo(), "sleep 30");
  closer.join();
  EXPECT_EQ(proc::proc.running(), 0);
  EXPECT_EQ(undone().size(), 1u);
}

TEST_F(SharedApp, ACloseSaysWhenTheAppIsStillStarting) {
  proc::shared_app_wait = 50ms;
  proc::begin_launch_for_test();
  const auto launch = proc::proc.current_launch();
  bool streams_ended = false;
  EXPECT_FALSE(proc::proc.terminate());
  EXPECT_FALSE(proc::proc.quit_launch(launch, [&streams_ended]() {
    streams_ended = true;
  }));
  EXPECT_FALSE(streams_ended);
  EXPECT_FALSE(proc::proc.wait_until_settled(0ms, launch));
  EXPECT_TRUE(proc::proc.wait_until_settled(0ms, launch - 1));

  // Giving up is final: the app runs on.
  proc::seed_shared_app_for_test(app_with_undo(), "sleep 30");
  EXPECT_EQ(proc::proc.running(), 4711);
  EXPECT_TRUE(undone().empty());
}

TEST_F(SharedApp, ALaunchThatWaitedTooLongNeverStarts) {
  proc::shared_app_wait = 50ms;
  proc::begin_launch_for_test();
  auto late = app_with_undo();
  late.id = "4712";
  late.uuid = "late-app-test";
  const auto session = std::make_shared<rtsp_stream::launch_session_t>();
  EXPECT_EQ(proc::proc.execute(late, session), 503);
  EXPECT_FALSE(session->launch_error_message.empty());
  EXPECT_EQ(session->app_launch, 0u);

  proc::seed_shared_app_for_test(app_with_undo(), "sleep 30");
  std::this_thread::sleep_for(200ms);
  EXPECT_EQ(proc::proc.running(), 4711);
  EXPECT_EQ(proc::proc.get_running_app_uuid(), "shared-app-test");
}
