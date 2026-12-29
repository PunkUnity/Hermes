/**
 * @file tests/unit/platform/test_layout_recovery.cpp
 * @brief Test that the monitors come back when a virtual display goes.
 */
#include "../../tests_common.h"

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <src/platform/linux/misc.h>
#include <src/platform/linux/virtual_display.h>
#include <string>
#include <string_view>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace std::literals;

namespace VDISPLAY {
  void set_evdi_displays_for_test(const std::vector<int> &fds, std::function<bool(std::string_view, int)> on_call);
  bool remove_evdi_display_for_test(int fd);
  void set_layouts_for_test(int fd, const std::map<std::string, int> &kscreen_outputs, const std::string &mutter_layout);
  void set_exclusive_for_test();
  bool startup_recovery_blocks_for_test();
  bool retry_pending_restores_for_test();
  void open_vdisplay_device_for_test();
  void stop_evdi_events_for_test();
}  // namespace VDISPLAY

namespace {
  /** A display on a host where nobody is logged in, with a state directory of its own. */
  class LayoutRecovery: public ::testing::Test {
  protected:
    void SetUp() override {
      directory = std::filesystem::temp_directory_path() / ("hermes-layout-" + std::to_string(::getpid()));
      std::filesystem::create_directories(directory / "hermes");
      for (const auto *name : {"XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP", "WAYLAND_DISPLAY", "DISPLAY"}) {
        set_variable(name, nullptr);
      }
      set_variable("XDG_STATE_HOME", directory.c_str());
    }

    void TearDown() override {
      VDISPLAY::stop_evdi_events_for_test();
      for (const int fd : opened) {
        ::close(fd);
      }
      window_system = previous_window_system;
      for (const auto &[name, value] : variables) {
        value ? ::setenv(name.c_str(), value->c_str(), 1) : ::unsetenv(name.c_str());
      }
      std::filesystem::remove_all(directory);
    }

    int event() {
      return opened.emplace_back(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
    }

    /** Make a display for each descriptor, and write down in "calls" when one goes. */
    void run(const std::vector<int> &fds) {
      VDISPLAY::set_evdi_displays_for_test(fds, [this](std::string_view call, int) {
        if (call == "disconnect") {
          std::ofstream {directory / "calls", std::ios::app} << "disconnect\n";
        }
        return false;
      });
    }

    void set_variable(const char *name, const char *value) {
      const char *previous = std::getenv(name);
      variables.emplace(name, previous ? std::optional<std::string> {previous} : std::nullopt);
      value ? ::setenv(name, value, 1) : ::unsetenv(name);
    }

    /** Put a program of this name in front of the real one. */
    void fake_program(const std::string &name, const std::string &script) {
      std::ofstream {directory / name} << "#!/bin/sh\ncd '" << directory.string() << "'\n" << script;
      std::filesystem::permissions(directory / name, std::filesystem::perms::owner_all);
      set_variable("PATH", (directory.string() + ':' + std::getenv("PATH")).c_str());
    }

    /** A display server's socket. A name that starts with @ is an abstract one. */
    void listen_on(const std::string &name) {
      const int fd = opened.emplace_back(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
      sockaddr_un address {.sun_family = AF_UNIX};
      ASSERT_LT(name.size(), sizeof(address.sun_path));
      name.copy(address.sun_path, name.size());
      if (name.front() == '@') {
        address.sun_path[0] = 0;
      }
      const auto length = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + name.size());
      ASSERT_EQ(::bind(fd, reinterpret_cast<const sockaddr *>(&address), length), 0);
      ASSERT_EQ(::listen(fd, 8), 0);
    }

    static std::string read(const std::filesystem::path &path) {
      std::ifstream file {path};
      return {std::istreambuf_iterator<char> {file}, {}};
    }

    std::vector<int> opened;
    std::filesystem::path directory;
    std::map<std::string, std::optional<std::string>> variables;
    window_system_e previous_window_system = window_system;
  };
}  // namespace

TEST_F(LayoutRecovery, ADisplayGoesAfterALogoutAndTheMonitorsStayRecorded) {
  const int fd = event();
  run({fd});
  VDISPLAY::set_layouts_for_test(fd, {{"DP-1", 1}, {"HDMI-A-1", 2}}, {});
  EXPECT_TRUE(VDISPLAY::remove_evdi_display_for_test(fd));
  EXPECT_FALSE(VDISPLAY::getEvdiBuffer("evdi-test-" + std::to_string(fd)));
  EXPECT_EQ(read(directory / "hermes/saved-primary"), "DP-1 1\nHDMI-A-1 2\n");
}

TEST_F(LayoutRecovery, MonitorsSavedOnKdeDoNotBlockADisplayOnAnotherDesktop) {
  const auto socket = (directory / "wayland").string();
  listen_on(socket);
  set_variable("WAYLAND_DISPLAY", socket.c_str());
  set_variable("XDG_CURRENT_DESKTOP", "GNOME");
  window_system = window_system_e::WAYLAND;
  std::ofstream {directory / "hermes/saved-primary"} << "DP-1 1\n";
  EXPECT_FALSE(VDISPLAY::startup_recovery_blocks_for_test());
  EXPECT_EQ(read(directory / "hermes/saved-primary"), "DP-1 1\n");
}

TEST_F(LayoutRecovery, ARestartAtTheLoginScreenDoesNotBlockADisplay) {
  // The environment Hermes was started with still names KDE.
  set_variable("XDG_CURRENT_DESKTOP", "KDE");
  fake_program("kscreen-doctor", "exit 1\n");
  if (::access("/usr/bin/kscreen-doctor", X_OK) != 0) {
    GTEST_SKIP() << "KScreen is not installed";
  }
  std::ofstream {directory / "hermes/saved-primary"} << "DP-1 1\n";
  EXPECT_FALSE(VDISPLAY::startup_recovery_blocks_for_test());
  EXPECT_EQ(read(directory / "hermes/saved-primary"), "DP-1 1\n");
}

TEST_F(LayoutRecovery, MutterGetsItsLayoutBackBeforeTheDisplayGoes) {
  fake_program("gdbus", "echo gdbus >> calls\n");

  const int fd = event();
  run({fd});
  VDISPLAY::set_layouts_for_test(fd, {}, "([(0, 0, 1.0, 0, true, [('DVI-I-1', 'mode', {})])])");
  EXPECT_TRUE(VDISPLAY::remove_evdi_display_for_test(fd));
  EXPECT_EQ(read(directory / "calls"), "gdbus\ndisconnect\n");
}

TEST_F(LayoutRecovery, ADisplayAtTheLoginScreenLeavesTheRecordAlone) {
  const int fd = event();
  const int next = event();
  run({fd, next});
  VDISPLAY::set_layouts_for_test(fd, {{"DP-1", 1}}, {});
  EXPECT_TRUE(VDISPLAY::remove_evdi_display_for_test(fd));
  VDISPLAY::set_layouts_for_test(next, {}, {});
  EXPECT_TRUE(VDISPLAY::remove_evdi_display_for_test(next));
  EXPECT_EQ(read(directory / "hermes/saved-primary"), "DP-1 1\n");
}

TEST_F(LayoutRecovery, TheMonitorsComeBackAtTheNextLogin) {
  const int fd = event();
  run({fd});
  VDISPLAY::set_layouts_for_test(fd, {{"DP-1", 1}}, {});
  EXPECT_TRUE(VDISPLAY::remove_evdi_display_for_test(fd));
  EXPECT_TRUE(VDISPLAY::retry_pending_restores_for_test());
  EXPECT_EQ(read(directory / "hermes/saved-primary"), "DP-1 1\n");

  // The user logs in, and KScreen needs a moment longer than KWin's socket.
  fake_program("kscreen-doctor", R"(
[ -e ready ] || exit 1
if [ "$1" = -j ]; then
  [ -e lit ] && enabled=true || enabled=false
  echo "{\"outputs\": [{\"name\": \"DP-1\", \"connected\": true, \"enabled\": $enabled, \"priority\": 1}]}"
else
  touch lit
fi
)");
  set_variable("XDG_CURRENT_DESKTOP", "KDE");
  if (::access("/usr/bin/kscreen-doctor", X_OK) != 0) {
    GTEST_SKIP() << "KScreen is not installed";
  }
  const auto socket = (directory / "wayland").string();
  listen_on(socket);
  set_variable("WAYLAND_DISPLAY", socket.c_str());
  window_system = window_system_e::WAYLAND;
  EXPECT_TRUE(VDISPLAY::retry_pending_restores_for_test());
  EXPECT_FALSE(VDISPLAY::recoverPhysicalDisplays());
  EXPECT_EQ(read(directory / "hermes/saved-primary"), "DP-1 1\n");

  std::ofstream {directory / "ready"};
  EXPECT_TRUE(VDISPLAY::retry_pending_restores_for_test());
  EXPECT_TRUE(VDISPLAY::recoverPhysicalDisplays());
  EXPECT_TRUE(std::filesystem::exists(directory / "lit"));
  EXPECT_FALSE(std::filesystem::exists(directory / "hermes/saved-primary"));
}

TEST_F(LayoutRecovery, TheLoginScreensXServerIsNotTheDesktop) {
  if (VDISPLAY::graphicalSessionPresent() != false) {
    GTEST_SKIP() << "Somebody is logged in, or logind cannot say";
  }
  listen_on("@/tmp/.X11-unix/X" + std::to_string(::getpid()));
  set_variable("DISPLAY", (":" + std::to_string(::getpid())).c_str());
  window_system = window_system_e::X11;

  const int fd = event();
  run({fd});
  VDISPLAY::set_layouts_for_test(fd, {{"DP-1", 1}}, {});
  EXPECT_TRUE(VDISPLAY::remove_evdi_display_for_test(fd));
}

TEST_F(LayoutRecovery, MutterGetsThePhysicalLayoutWhenTheVirtualModeIsGone) {
  fake_program("gdbus", R"sh(
case "$*" in
  *GetCurrentState*) echo "(uint32 2, [(('DP-2', 'V', 'P', 'S'), [('1920x1080@60.000', 1920, 1080, 60.0, 1.0, [1.0], {'is-current': <true>})], {})], [(0, 0, 1.0, uint32 0, true, [('DP-2', 'V', 'P', 'S')], {})], {'layout-mode': <uint32 1>})" ;;
  *old-mode*) exit 1 ;;
  *DP-2*) echo physical >> calls ;;
esac
)sh");
  std::ofstream {directory / "hermes/saved-mutter-layout"} << "[(0, 0, 1.0, uint32 0, true, [('DP-2', '1920x1080@60.000', @a{sv} {})])]\n";

  const int fd = event();
  run({fd});
  VDISPLAY::set_layouts_for_test(fd, {}, "[(0, 0, 1.0, uint32 0, true, [('DVI-I-1', 'old-mode', @a{sv} {})])]");
  EXPECT_TRUE(VDISPLAY::remove_evdi_display_for_test(fd));
  // Mutter checks a layout before it takes it.
  EXPECT_EQ(read(directory / "calls"), "physical\nphysical\ndisconnect\n");
  EXPECT_FALSE(std::filesystem::exists(directory / "hermes/saved-mutter-layout"));
}

TEST_F(LayoutRecovery, MutterLeavesTheLayoutAloneWhileAnotherDisplayIsActive) {
  fake_program("gdbus", "echo gdbus >> calls\n");
  const int first = event();
  const int second = event();
  run({first, second});
  VDISPLAY::set_layouts_for_test(first, {}, "([(0, 0, 1.0, 0, true, [('DP-2', 'mode', {})])])");
  EXPECT_TRUE(VDISPLAY::remove_evdi_display_for_test(first));
  EXPECT_EQ(read(directory / "calls"), "disconnect\n");
}

TEST_F(LayoutRecovery, ALogoutEndsWhatWasOwedToMutter) {
  fake_program("gdbus", "exit 1\n");
  std::ofstream {directory / "hermes/saved-mutter-layout"} << "[(0, 0, 1.0, uint32 0, true, [('DP-2', '1920x1080@60.000', @a{sv} {})])]\n";
  const int fd = event();
  run({fd});
  VDISPLAY::set_layouts_for_test(fd, {}, "[(0, 0, 1.0, uint32 0, true, [('DVI-I-1', 'mode', @a{sv} {})])]");
  EXPECT_TRUE(VDISPLAY::remove_evdi_display_for_test(fd));
  EXPECT_FALSE(std::filesystem::exists(directory / "hermes/saved-mutter-layout"));
}

TEST_F(LayoutRecovery, OneX11MonitorThatStaysOffIsAFailure) {
  fake_program("xrandr", R"(
case "$*" in
  --query) printf 'Screen 0:\nDP-1 connected 0x0\nDP-2 connected 0x0\nDP-3 disconnected\n' ;;
  *DP-1*) [ -e ready ] ;;
esac
)");
  window_system = window_system_e::X11;
  VDISPLAY::set_exclusive_for_test();

  EXPECT_FALSE(VDISPLAY::restoreExclusiveVirtualDisplay());
  EXPECT_FALSE(VDISPLAY::recoverPhysicalDisplays());

  std::ofstream {directory / "ready"};
  EXPECT_TRUE(VDISPLAY::recoverPhysicalDisplays());
}

TEST_F(LayoutRecovery, AnXServerThatDoesNotAnswerIsAFailure) {
  fake_program("xrandr", "[ -e ready ] && echo 'DP-1 connected 0x0'\n");
  window_system = window_system_e::X11;
  VDISPLAY::set_exclusive_for_test();

  EXPECT_FALSE(VDISPLAY::recoverPhysicalDisplays());

  std::ofstream {directory / "ready"};
  EXPECT_TRUE(VDISPLAY::recoverPhysicalDisplays());
}

TEST_F(LayoutRecovery, MutterGetsTheSavedLayoutAfterAFailedRestore) {
  fake_program("gdbus", R"sh(
[ -e ready ] || exit 1
case "$*" in
  *GetCurrentState*) echo "(uint32 2, [(('DP-2', 'V', 'P', 'S'), [('1920x1080@60.000', 1920, 1080, 60.0, 1.0, [1.0], {'is-current': <true>})], {})], [(0, 0, 1.0, uint32 0, true, [('DP-2', 'V', 'P', 'S')], {})], {'layout-mode': <uint32 1>})" ;;
  *DP-2*) touch applied ;;
esac
)sh");
  set_variable("XDG_CURRENT_DESKTOP", "GNOME");
  const auto socket = (directory / "wayland").string();
  listen_on(socket);
  set_variable("WAYLAND_DISPLAY", socket.c_str());
  window_system = window_system_e::WAYLAND;
  const auto saved = directory / "hermes/saved-mutter-layout";
  const std::string layout = "[(0, 0, 1.0, uint32 0, true, [('DP-2', '1920x1080@60.000', @a{sv} {})])]";
  std::ofstream {saved} << layout << '\n';
  VDISPLAY::set_exclusive_for_test();
  const int fd = event();
  run({fd});
  VDISPLAY::set_layouts_for_test(fd, {}, layout);

  EXPECT_FALSE(VDISPLAY::recoverPhysicalDisplays());
  EXPECT_FALSE(VDISPLAY::recoverPhysicalDisplays());
  EXPECT_TRUE(std::filesystem::exists(saved));

  std::ofstream {directory / "ready"};
  EXPECT_TRUE(VDISPLAY::recoverPhysicalDisplays());
  EXPECT_TRUE(std::filesystem::exists(directory / "applied"));
  EXPECT_FALSE(std::filesystem::exists(saved));
  EXPECT_TRUE(VDISPLAY::remove_evdi_display_for_test(fd));
}

TEST(VirtualDisplayDriver, ClosingItDoesNotWaitForTheNextCheck) {
  VDISPLAY::open_vdisplay_device_for_test();
  ASSERT_TRUE(VDISPLAY::startPingThread({}));
  std::this_thread::sleep_for(50ms);
  const auto started = std::chrono::steady_clock::now();
  VDISPLAY::closeVDisplayDevice();
  EXPECT_LT(std::chrono::steady_clock::now() - started, 2s);
}
