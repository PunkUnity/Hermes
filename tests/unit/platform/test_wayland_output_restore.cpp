/**
 * @file tests/unit/platform/test_wayland_output_restore.cpp
 * @brief Test turning the physical outputs off and on again through wlr-output-management.
 *
 * A failed restore leaves the monitors dark, and a real compositor does not
 * fail on request. So these run against a small one made for the test: it
 * speaks just enough of the protocol, on a socket of its own.
 */
#include "../../tests_common.h"

#ifdef HERMES_BUILD_WAYLAND

  #include <src/platform/linux/misc.h>
  #include <src/platform/linux/virtual_display.h>
  #include <src/platform/linux/wayland.h>

  #include <atomic>
  #include <chrono>
  #include <cstdint>
  #include <cstdlib>
  #include <cstring>
  #include <filesystem>
  #include <map>
  #include <mutex>
  #include <optional>
  #include <poll.h>
  #include <string>
  #include <sys/socket.h>
  #include <sys/un.h>
  #include <thread>
  #include <unistd.h>
  #include <vector>

using namespace std::chrono_literals;

namespace VDISPLAY {
  void set_exclusive_for_test();
}

namespace {

  struct fake_mode_t {
    int width;
    int height;
  };

  struct fake_head_t {
    bool enabled;
    int x;
    fake_mode_t mode;
    std::vector<fake_mode_t> modes;
  };

  class FakeCompositor {
  public:
    explicit FakeCompositor(std::map<std::string, fake_head_t> outputs):
        heads {std::move(outputs)} {
      path = std::filesystem::temp_directory_path() / ("hermes-wl-" + std::to_string(::getpid()));
      std::filesystem::remove(path);
      sockaddr_un address {};
      address.sun_family = AF_UNIX;
      path.string().copy(address.sun_path, sizeof(address.sun_path) - 1);
      listener = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
      EXPECT_EQ(::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)), 0);
      EXPECT_EQ(::listen(listener, 4), 0);
      thread = std::thread {[this] {
        run();
      }};
    }

    ~FakeCompositor() {
      stopping = true;
      thread.join();
      ::close(listener);
      std::filesystem::remove(path);
    }

    fake_head_t head(const std::string &name) {
      std::lock_guard lock {mutex};
      return heads.at(name);
    }

    void change(const std::string &name, const fake_head_t &head) {
      std::lock_guard lock {mutex};
      heads[name] = head;
    }

    std::filesystem::path path;
    std::atomic<int> refusals {0};  ///< How many of the next layouts to refuse.
    std::atomic<int> applied {0};  ///< How many layouts were submitted.

  private:
    /** One client. Every object it can name is looked up by id. */
    struct client_t {
      int fd;
      std::uint32_t next_id {0xff000000};
      std::uint32_t registry {0};
      std::uint32_t manager {0};
      std::uint32_t configuration {0};
      std::map<std::uint32_t, std::string> head_ids;
      std::map<std::uint32_t, fake_mode_t> mode_ids;
      std::map<std::uint32_t, std::string> configured_ids;
      std::map<std::string, fake_head_t> wanted;
    };

    class event_t {
    public:
      event_t &number(std::uint32_t value) {
        words.push_back(value);
        return *this;
      }

      event_t &text(const std::string &value) {
        number(value.size() + 1);
        const auto at = words.size();
        words.resize(at + (value.size() + 4) / 4);
        std::memcpy(&words[at], value.c_str(), value.size() + 1);
        return *this;
      }

      void send(const client_t &client, std::uint32_t object, std::uint32_t opcode) {
        const std::uint32_t size = (words.size() + 2) * 4;
        words.insert(words.begin(), {object, size << 16 | opcode});
        [[maybe_unused]] const auto sent = ::send(client.fd, words.data(), size, MSG_NOSIGNAL);
      }

    private:
      std::vector<std::uint32_t> words;
    };

    bool wait_for(int fd) {
      while (!stopping) {
        pollfd entry {fd, POLLIN, 0};
        if (::poll(&entry, 1, 10) == 1) {
          return true;
        }
      }
      return false;
    }

    void run() {
      while (wait_for(listener)) {
        client_t client {::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC)};
        std::uint32_t header[2];
        while (wait_for(client.fd) && ::recv(client.fd, header, sizeof(header), MSG_WAITALL) == sizeof(header)) {
          std::vector<std::uint32_t> body((header[1] >> 16) / 4 - 2);
          if (!body.empty() && ::recv(client.fd, body.data(), body.size() * 4, MSG_WAITALL) != static_cast<ssize_t>(body.size() * 4)) {
            break;
          }
          std::lock_guard lock {mutex};
          request(client, header[0], header[1] & 0xffff, body);
        }
        ::close(client.fd);
      }
    }

    void request(client_t &client, std::uint32_t object, std::uint32_t opcode, const std::vector<std::uint32_t> &body) {
      if (object == 1 && opcode == 0) {  // wl_display.sync
        event_t {}.number(0).send(client, body[0], 0);
        event_t {}.number(body[0]).send(client, 1, 1);
      } else if (object == 1) {  // wl_display.get_registry
        client.registry = body[0];
        event_t {}.number(1).text("zwlr_output_manager_v1").number(1).send(client, client.registry, 0);
      } else if (object == client.registry) {  // bind
        client.manager = body.back();
        announce(client);
      } else if (object == client.manager && opcode == 0) {  // create_configuration
        client.configuration = body[0];
        client.wanted = heads;
      } else if (object == client.configuration && opcode == 0) {  // enable_head
        const auto &name = client.head_ids.at(body[1]);
        client.configured_ids[body[0]] = name;
        client.wanted[name].enabled = true;
      } else if (object == client.configuration && opcode == 1) {  // disable_head
        client.wanted[client.head_ids.at(body[0])].enabled = false;
      } else if (object == client.configuration && opcode == 2) {  // apply
        ++applied;
        const bool refused = refusals > 0 && refusals-- > 0;
        if (!refused) {
          heads = client.wanted;
        }
        event_t {}.send(client, client.configuration, refused ? 1 : 0);
      } else if (const auto it = client.configured_ids.find(object); it != client.configured_ids.end()) {
        if (opcode == 0) {  // set_mode
          client.wanted[it->second].mode = client.mode_ids.at(body[0]);
        } else if (opcode == 2) {  // set_position
          client.wanted[it->second].x = static_cast<int>(body[0]);
        }
      }
    }

    void announce(client_t &client) {
      for (const auto &[name, head] : heads) {
        const auto id = client.next_id++;
        client.head_ids[id] = name;
        event_t {}.number(id).send(client, client.manager, 0);
        event_t {}.text(name).send(client, id, 0);
        std::uint32_t current = 0;
        for (const auto &mode : head.modes) {
          const auto mode_id = client.next_id++;
          client.mode_ids[mode_id] = mode;
          event_t {}.number(mode_id).send(client, id, 3);
          event_t {}.number(mode.width).number(mode.height).send(client, mode_id, 0);
          if (mode.width == head.mode.width && mode.height == head.mode.height) {
            current = mode_id;
          }
        }
        event_t {}.number(head.enabled).send(client, id, 4);
        if (head.enabled) {
          event_t {}.number(current).send(client, id, 5);
          event_t {}.number(head.x).number(0).send(client, id, 6);
        }
      }
      event_t {}.number(1).send(client, client.manager, 1);
    }

    std::mutex mutex;
    std::map<std::string, fake_head_t> heads;
    int listener {-1};
    std::atomic<bool> stopping {false};
    std::thread thread;
  };

  class WaylandOutputRestoreTest: public ::testing::Test {
  protected:
    void SetUp() override {
      set_variable("WAYLAND_DISPLAY", compositor.path.c_str());
      set_variable("XDG_CURRENT_DESKTOP", "sway");
    }

    void TearDown() override {
      // The saved layout outlives a test, so none may be left behind.
      compositor.refusals = 0;
      EXPECT_TRUE(wl::restore_virtual_output_layout());
      window_system = previous_window_system;
      for (const auto &[name, value] : variables) {
        value ? ::setenv(name.c_str(), value->c_str(), 1) : ::unsetenv(name.c_str());
      }
    }

    void set_variable(const char *name, const char *value) {
      const char *previous = std::getenv(name);
      variables.emplace(name, previous ? std::optional<std::string> {previous} : std::nullopt);
      ::setenv(name, value, 1);
    }

    static bool take_the_desktop() {
      return wl::configure_virtual_output("HERMES-1", 1280, 800, 60000, true);
    }

    FakeCompositor compositor {{
      {"DP-1", {true, 0, {2560, 1440}, {{1920, 1080}, {2560, 1440}}}},
      {"HERMES-1", {true, 2560, {1280, 800}, {{1280, 800}}}},
    }};
    std::map<std::string, std::optional<std::string>> variables;
    window_system_e previous_window_system = window_system;
  };

}  // namespace

TEST_F(WaylandOutputRestoreTest, TheMonitorComesBackAsItWas) {
  ASSERT_TRUE(take_the_desktop());
  EXPECT_FALSE(compositor.head("DP-1").enabled);

  EXPECT_TRUE(wl::restore_virtual_output_layout());
  EXPECT_TRUE(compositor.head("DP-1").enabled);
  EXPECT_EQ(compositor.head("DP-1").mode.width, 2560);
  EXPECT_EQ(compositor.applied, 2);
}

TEST_F(WaylandOutputRestoreTest, ARefusedRestoreIsTriedAgain) {
  ASSERT_TRUE(take_the_desktop());
  compositor.refusals = 2;

  EXPECT_TRUE(wl::restore_virtual_output_layout());
  EXPECT_TRUE(compositor.head("DP-1").enabled);
}

TEST_F(WaylandOutputRestoreTest, AFailedRestoreIsReportedAndCanBeRepeated) {
  ASSERT_TRUE(take_the_desktop());
  compositor.refusals = 100;
  EXPECT_FALSE(wl::restore_virtual_output_layout());
  EXPECT_FALSE(compositor.head("DP-1").enabled);

  compositor.refusals = 0;
  EXPECT_TRUE(wl::restore_virtual_output_layout());
  EXPECT_TRUE(compositor.head("DP-1").enabled);
}

TEST_F(WaylandOutputRestoreTest, TheRecoveryRequestTriesAgainAfterAFailedStreamEnd) {
  window_system = window_system_e::WAYLAND;
  // Another test may have left a failed restore behind.
  VDISPLAY::recoverPhysicalDisplays();
  ASSERT_TRUE(take_the_desktop());
  VDISPLAY::set_exclusive_for_test();
  compositor.refusals = 100;
  EXPECT_FALSE(VDISPLAY::restoreExclusiveVirtualDisplay());
  EXPECT_FALSE(VDISPLAY::recoverPhysicalDisplays());

  compositor.refusals = 0;
  EXPECT_TRUE(VDISPLAY::recoverPhysicalDisplays());
  EXPECT_TRUE(compositor.head("DP-1").enabled);
}

TEST_F(WaylandOutputRestoreTest, AMonitorWithoutItsEarlierModeStillComesBack) {
  ASSERT_TRUE(take_the_desktop());
  compositor.change("DP-1", {false, 0, {0, 0}, {{1920, 1080}}});

  EXPECT_TRUE(wl::restore_virtual_output_layout());
  EXPECT_TRUE(compositor.head("DP-1").enabled);
  EXPECT_EQ(compositor.head("DP-1").mode.width, 1920);
}

TEST_F(WaylandOutputRestoreTest, TheNextStreamKeepsTheLayoutThatIsStillOwed) {
  ASSERT_TRUE(take_the_desktop());
  compositor.refusals = 100;
  ASSERT_FALSE(wl::restore_virtual_output_layout());
  compositor.refusals = 0;
  // A monitor plugged in since then is not in the saved layout yet.
  compositor.change("DP-2", {true, 2560, {1920, 1080}, {{1920, 1080}}});

  ASSERT_TRUE(take_the_desktop());
  EXPECT_FALSE(compositor.head("DP-2").enabled);

  EXPECT_TRUE(wl::restore_virtual_output_layout());
  EXPECT_TRUE(compositor.head("DP-1").enabled);
  EXPECT_EQ(compositor.head("DP-1").mode.width, 2560);
  EXPECT_TRUE(compositor.head("DP-2").enabled);
  EXPECT_EQ(compositor.head("DP-2").x, 2560);
}

#endif  // HERMES_BUILD_WAYLAND
