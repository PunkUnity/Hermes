/**
 * @file tests/unit/platform/test_evdi_events.cpp
 * @brief Test the EVDI event pump on eventfds in place of EVDI devices.
 */
#include "../../tests_common.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <src/platform/linux/evdi_wait.h>
#include <src/platform/linux/virtual_display.h>
#include <src/video.h>
#include <string>
#include <string_view>
#include <sys/eventfd.h>
#include <thread>
#include <fcntl.h>
#include <unistd.h>
#include <utility>
#include <vector>

using namespace std::literals;

namespace VDISPLAY {
  void set_evdi_displays_for_test(const std::vector<int> &fds, std::function<bool(std::string_view, int)> on_call);
  bool remove_evdi_display_for_test(int fd);
  int find_evdi_device_for_test(int count, bool can_add, const std::filesystem::path &drm_class);
  std::vector<unsigned char> evdi_edid_for_test(uint32_t width, uint32_t height, uint32_t refresh_rate);
  uint32_t hermes_kms_rate_for_test(int refresh_rate, int driver_fd = -1);
  void stop_evdi_events_for_test();
}  // namespace VDISPLAY

namespace platf {
  std::shared_ptr<display_t> kms_display(mem_type_e hwdevice_type, const std::string &display_name, const video::config_t &config, display_refusal_t *refusal = nullptr);
}  // namespace platf

namespace {
  using steady = std::chrono::steady_clock;

  /** A descriptor whose device is gone: poll() reports POLLHUP and never POLLIN. */
  int gone_descriptor() {
    int fds[2];
    EXPECT_EQ(::pipe(fds), 0);
    ::close(fds[1]);
    return fds[0];
  }

  class EvdiEvents: public ::testing::Test {
  protected:
    void TearDown() override {
      VDISPLAY::stop_evdi_events_for_test();
      for (const int fd : opened) {
        ::close(fd);
      }
    }

    int event(unsigned int count = 0, int flags = 0) {
      return opened.emplace_back(::eventfd(count, EFD_CLOEXEC | EFD_NONBLOCK | flags));
    }

    void run(const std::vector<int> &fds) {
      VDISPLAY::set_evdi_displays_for_test(fds, [this](std::string_view call, int) {
        if (call != "get_event_ready" && call != "power_event") {
          std::lock_guard lock {calls_mutex};
          calls.emplace_back(call);
        }
        if (call == "get_event_ready") {
          ++checks;
        } else if (call == "handle_events") {
          return update_ready.load();
        } else if (call == "power_event") {
          return power_event.load();
        } else if (call == "request_update") {
          ++requests;
          return frame_waiting.load();
        } else if (call == "grab_pixels") {
          ++grabs;
          std::this_thread::sleep_for(grab_time);
          return can_be_grabbed.load();
        }
        return false;
      });
    }

    /** How many frames the display on this descriptor has delivered. */
    static uint64_t frames(int fd) {
      return VDISPLAY::getEvdiBuffer("evdi-test-" + std::to_string(fd))->frame_number();
    }

    /** The calls so far, from this many before the last one with this name. */
    std::vector<std::string> calls_around(std::string_view name, int before) {
      std::lock_guard lock {calls_mutex};
      const auto found = std::find(calls.rbegin(), calls.rend(), name);
      if (found == calls.rend() || calls.rend() - found <= before) {
        return {};
      }
      return {found.base() - 1 - before, calls.end()};
    }

    static bool eventually(const std::function<bool()> &condition) {
      for (const auto end = steady::now() + 5s; steady::now() < end; std::this_thread::sleep_for(1ms)) {
        if (condition()) {
          return true;
        }
      }
      return false;
    }

    std::vector<int> opened;
    std::chrono::milliseconds grab_time {0};
    std::atomic<int> checks {0};
    std::atomic<int> requests {0};
    std::atomic<int> grabs {0};
    /** Whether an event means a new frame, and not a power or mode change. */
    std::atomic<bool> update_ready {true};
    std::atomic<bool> power_event {false};
    /** The answer to a request: a frame can be grabbed without an event. */
    std::atomic<bool> frame_waiting {false};
    /** False for a frame from before the display was connected. */
    std::atomic<bool> can_be_grabbed {true};
    std::mutex calls_mutex;
    std::vector<std::string> calls;
  };
}  // namespace

TEST(EvdiWait, AnEventEndsTheWait) {
  const int fd = ::eventfd(0, EFD_CLOEXEC);
  std::vector<pollfd> descriptors {{fd, POLLIN, 0}};
  const auto started = steady::now();
  std::jthread signal {[fd] {
    std::this_thread::sleep_for(20ms);
    ::eventfd_write(fd, 1);
  }};
  VDISPLAY::wait_for_evdi_event(descriptors, started + 5s);
  EXPECT_GE(steady::now() - started, 20ms);
  EXPECT_LT(steady::now() - started, 4s);
  signal.join();
  ::close(fd);
}

TEST(EvdiWait, WithoutAnEventItLastsUntilTheDeadline) {
  const int fd = ::eventfd(0, EFD_CLOEXEC);
  for (std::vector<pollfd> descriptors : {std::vector<pollfd> {}, std::vector<pollfd> {{fd, POLLIN, 0}}, std::vector<pollfd> {{-1, POLLIN, 0}}}) {
    const auto deadline = steady::now() + 10ms;
    VDISPLAY::wait_for_evdi_event(descriptors, deadline);
    EXPECT_GE(steady::now(), deadline);
  }
  ::close(fd);
}

TEST(EvdiWait, ADeadlineInThePastStillLeavesAPause) {
  const int fd = ::eventfd(1, EFD_CLOEXEC);
  std::vector<pollfd> descriptors {{fd, POLLIN, 0}};
  const auto started = steady::now();
  VDISPLAY::wait_for_evdi_event(descriptors, started - 1ms);
  EXPECT_GE(steady::now() - started, 1ms);
  ::close(fd);
}

TEST(EvdiWait, ADeadDescriptorNeitherEndsTheWaitNorHidesOthers) {
  const int gone = gone_descriptor();
  const int closed = ::dup(gone);
  ::close(closed);
  std::vector<pollfd> descriptors {{gone, POLLIN, 0}, {closed, POLLIN, 0}};
  const auto deadline = steady::now() + 10ms;
  VDISPLAY::wait_for_evdi_event(descriptors, deadline);
  EXPECT_GE(steady::now(), deadline);

  const int fd = ::eventfd(1, EFD_CLOEXEC);
  descriptors = {{gone, POLLIN, 0}, {fd, POLLIN, 0}};
  const auto started = steady::now();
  VDISPLAY::wait_for_evdi_event(descriptors, started + 5s);
  EXPECT_LT(steady::now() - started, 4s);
  ::close(fd);
  ::close(gone);
}

TEST_F(EvdiEvents, AQuietDisplayIsNotCheckedEveryMillisecond) {
  const int fd = event();
  const auto started = steady::now();
  run({fd});
  std::this_thread::sleep_for(300ms);
  const int checked = checks;
  EXPECT_LE(checked, 2 * ((steady::now() - started) / 5ms));
  ::eventfd_write(fd, 1);
  EXPECT_TRUE(eventually([&] {
    return frames(fd) == 1;
  }));
}

TEST_F(EvdiEvents, ALostDeviceDoesNotSpinOrStopTheOthers) {
  const int gone = opened.emplace_back(gone_descriptor());
  const int fd = event();
  const auto started = steady::now();
  run({gone, fd});
  std::this_thread::sleep_for(300ms);
  const int checked = checks;
  EXPECT_LE(checked, 4 * ((steady::now() - started) / 5ms));
  ::eventfd_write(fd, 1);
  EXPECT_TRUE(eventually([&] {
    return frames(fd) == 1;
  }));
}

TEST_F(EvdiEvents, AReusedDescriptorNumberBelongsToTheNewDisplay) {
  const int fd = event();
  run({fd});
  ASSERT_TRUE(eventually([&] {
    return checks > 0;
  }));
  // The pump is most likely waiting on this number while it is replaced.
  run({});
  const int replacement = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  ASSERT_EQ(::dup3(replacement, fd, O_CLOEXEC), fd);
  ::close(replacement);
  run({fd});
  EXPECT_EQ(frames(fd), 0);
  ::eventfd_write(fd, 1);
  EXPECT_TRUE(eventually([&] {
    return frames(fd) == 1;
  }));
}

TEST_F(EvdiEvents, ABusyDisplayKeepsItsGrabLimitAndLeavesRoomForOthers) {
  // One readable event for every read, so this display always has a frame.
  const int busy = event(1000000, EFD_SEMAPHORE);
  const int fd = event();
  const auto started = steady::now();
  run({busy, fd});
  std::this_thread::sleep_for(200ms);
  const auto grabbed = frames(busy);
  const int checked = checks;
  const auto limit = (steady::now() - started) / 4167us + 1;
  EXPECT_GT(grabbed, 0);
  EXPECT_LE(grabbed, limit);
  EXPECT_LE(checked, 4 * limit);
  ::eventfd_write(fd, 1);
  EXPECT_TRUE(eventually([&] {
    return frames(fd) == 1;
  }));
}

TEST_F(EvdiEvents, SlowGrabsDoNotLockOutOtherThreads) {
  grab_time = 6ms;
  const int busy = event(1000000, EFD_SEMAPHORE);
  run({busy});
  ASSERT_TRUE(eventually([&] {
    return frames(busy) > 0;
  }));
  const auto started = steady::now();
  for (int i = 0; i < 20; ++i) {
    frames(busy);
    std::this_thread::sleep_for(1ms);
  }
  EXPECT_LT(steady::now() - started, 1s);
}

TEST_F(EvdiEvents, ALostAnswerIsRequestedAgainAfterASecond) {
  run({event()});
  ASSERT_TRUE(eventually([&] {
    return requests == 1;
  }));
  std::this_thread::sleep_for(500ms);
  EXPECT_EQ(requests, 1);
  EXPECT_TRUE(eventually([&] {
    return requests == 2;
  }));
}

TEST_F(EvdiEvents, APowerEventIsNoFrameAndDoesNotDelayTheNextOne) {
  const int fd = event();
  run({fd});
  ASSERT_TRUE(eventually([&] {
    return requests == 1;
  }));
  // After a grab, the limit would hold back the next frame for 4.2 ms.
  auto fastest = steady::duration::max();
  for (int round = 0; round < 30; ++round) {
    const int asked = requests;
    update_ready = false;
    const auto started = steady::now();
    ::eventfd_write(fd, 1);
    // A reconnect drops the pending request, so the pump has to ask again.
    ASSERT_TRUE(eventually([&] {
      return requests > asked;
    }));
    ASSERT_EQ(frames(fd), round);
    update_ready = true;
    ::eventfd_write(fd, 1);
    ASSERT_TRUE(eventually([&] {
      return frames(fd) == round + 1;
    }));
    fastest = std::min(fastest, steady::now() - started);
    std::this_thread::sleep_for(10ms);
  }
  EXPECT_LT(fastest, 4ms);
}

TEST_F(EvdiEvents, AFrameThatIsAlreadyWaitingIsGrabbedAfterAPowerEvent) {
  const int fd = event();
  run({fd});
  ASSERT_TRUE(eventually([&] {
    return requests == 1;
  }));
  update_ready = false;
  frame_waiting = true;
  ::eventfd_write(fd, 1);
  EXPECT_TRUE(eventually([&] {
    return frames(fd) > 0;
  }));
}

TEST_F(EvdiEvents, FailedGrabsKeepTheLimit) {
  // A failed grab still completes the page flip, so the next frame can be
  // waiting at once, again and again.
  frame_waiting = true;
  const int fd = event();
  const auto started = steady::now();
  run({fd});
  std::this_thread::sleep_for(200ms);
  const auto grabbed = frames(fd);
  const int requested = requests;
  const auto limit = (steady::now() - started) / 4167us + 1;
  EXPECT_GT(grabbed, 0);
  EXPECT_LE(grabbed, limit);
  EXPECT_LE(requested, 2 * limit);
}

TEST_F(EvdiEvents, AWaitingFrameIsGrabbedBeforeAReconnect) {
  const int fd = event();
  const auto name = "evdi-test-" + std::to_string(fd);
  run({fd});
  ASSERT_TRUE(eventually([&] {
    return requests == 1;
  }));
  ASSERT_EQ(VDISPLAY::changeDisplaySettings(name.c_str(), 1, 1, 60000), 0);
  EXPECT_EQ(calls_around("disconnect", 1).front(), "request_update");
  EXPECT_EQ(grabs, 0);

  // The driver can't give it out any more once the display is disconnected.
  frame_waiting = true;
  ASSERT_EQ(VDISPLAY::changeDisplaySettings(name.c_str(), 1, 1, 30000), 0);
  frame_waiting = false;
  auto around = calls_around("disconnect", 2);
  ASSERT_GE(around.size(), 4);
  around.resize(4);
  EXPECT_EQ(around, (std::vector<std::string> {"request_update", "grab_pixels", "disconnect", "connect"}));
  EXPECT_GE(frames(fd), 1);
}

TEST_F(EvdiEvents, AWaitingFrameIsGrabbedBeforeADisplayIsRemoved) {
  const int fd = event();
  run({fd});
  ASSERT_TRUE(eventually([&] {
    return requests == 1;
  }));
  frame_waiting = true;
  ASSERT_TRUE(VDISPLAY::remove_evdi_display_for_test(fd));
  EXPECT_EQ(calls_around("disconnect", 2), (std::vector<std::string> {"request_update", "grab_pixels", "disconnect", "unregister_buffer", "close"}));
}

TEST_F(EvdiEvents, AFrameThatCannotBeGrabbedYetIsNotPublishedAndDoesNotSpin) {
  frame_waiting = true;
  can_be_grabbed = false;
  const int fd = event();
  run({fd});
  std::this_thread::sleep_for(200ms);
  EXPECT_EQ(grabs, 1);
  EXPECT_EQ(frames(fd), 0);
  // The desktop's first mode set comes with an event, and doesn't have to wait.
  can_be_grabbed = true;
  update_ready = false;
  ::eventfd_write(fd, 1);
  EXPECT_TRUE(eventually([&] {
    return frames(fd) > 0;
  }));
}

TEST_F(EvdiEvents, ADisplayWhoseFrameStaysOutOfReachAfterACommitIsConnectedAgainOnce) {
  frame_waiting = true;
  can_be_grabbed = false;
  update_ready = false;
  power_event = true;
  const int fd = event();
  run({fd});
  ASSERT_TRUE(eventually([&] {
    return grabs == 1;
  }));
  // A mode set: its power event comes before its picture can be grabbed.
  ::eventfd_write(fd, 1);
  ASSERT_TRUE(eventually([&] {
    return grabs == 2;
  }));
  can_be_grabbed = true;
  std::this_thread::sleep_for(200ms);
  EXPECT_TRUE(calls_around("disconnect", 0).empty());
  // Any other commit: the picture stays out of reach, and the page flip is held.
  can_be_grabbed = false;
  ::eventfd_write(fd, 1);
  ASSERT_TRUE(eventually([&] {
    return !calls_around("connect", 0).empty();
  }));
  std::this_thread::sleep_for(200ms);
  EXPECT_EQ(calls_around("grab_pixels", 0), (std::vector<std::string> {"grab_pixels", "disconnect", "connect"}));
}

TEST_F(EvdiEvents, ANewSizeGetsABufferOfThatSizeAndANewRateKeepsTheOldOne) {
  const int fd = event();
  const auto name = "evdi-test-" + std::to_string(fd);
  run({fd});
  const auto old = VDISPLAY::getEvdiBuffer(name);
  ASSERT_EQ(VDISPLAY::changeDisplaySettings(name.c_str(), 1, 1, 30000), 0);
  EXPECT_EQ(VDISPLAY::getEvdiBuffer(name), old);
  EXPECT_FALSE(old->retired());

  ASSERT_EQ(VDISPLAY::changeDisplaySettings(name.c_str(), 4, 2, 30000), 0);
  const auto buffer = VDISPLAY::getEvdiBuffer(name);
  EXPECT_EQ(buffer->width(), 4);
  EXPECT_EQ(buffer->height(), 2);
  EXPECT_TRUE(old->retired());
  auto around = calls_around("disconnect", 0);
  ASSERT_GE(around.size(), 4);
  around.resize(4);
  EXPECT_EQ(around, (std::vector<std::string> {"disconnect", "unregister_buffer", "register_buffer", "connect"}));

  ::eventfd_write(fd, 1);
  EXPECT_TRUE(eventually([&] {
    return frames(fd) == 1;
  }));
  EXPECT_EQ(old->frame_number(), 0);
}

TEST_F(EvdiEvents, AStreamStartsAgainWhenTheDisplayGetsANewSize) {
  const int fd = event();
  const auto name = "evdi-test-" + std::to_string(fd);
  run({fd});
  video::config_t config {};
  config.framerate = 60;
  const auto display = platf::kms_display(platf::mem_type_e::system, name, config);
  ASSERT_TRUE(display);
  EXPECT_EQ(display->width, 1);
  const auto image = display->alloc_img();
  const auto end = steady::now() + 5s;
  bool changed = false;
  const auto status = display->capture(
    [&](std::shared_ptr<platf::img_t> &&, bool) {
      if (!std::exchange(changed, true)) {
        EXPECT_EQ(VDISPLAY::changeDisplaySettings(name.c_str(), 4, 2, 60000), 0);
      }
      return steady::now() < end;
    },
    [&](std::shared_ptr<platf::img_t> &out) {
      out = image;
      return true;
    },
    nullptr
  );
  EXPECT_EQ(status, platf::capture_e::reinit);
  EXPECT_EQ(platf::kms_display(platf::mem_type_e::system, name, config)->width, 4);
}

TEST(EvdiCapture, AFastGameDoesNotMakeTheWaitGrow) {
  const auto delay = 16666667ns;
  auto now = steady::now();
  auto next = now;
  // Half a minute of pictures at 120 Hz, each of which ends the wait.
  for (int picture = 0; picture < 3600; ++picture) {
    next = VDISPLAY::next_evdi_frame(next, now, delay);
    ASSERT_LE(next - now, 3 * delay);
    now += delay / 2;
  }
  // Then none: every wait lasts its full time, and they are a frame apart again.
  for (int wait = 0; wait < 10; ++wait) {
    now = std::max(now, next);
    next = VDISPLAY::next_evdi_frame(next, now, delay);
    ASSERT_EQ(next - now, delay);
  }
}

TEST(EvdiCapture, TheWaitIsShortAtALowFrameRate) {
  for (const auto delay : {1000ms, 500ms, 200ms}) {
    auto now = steady::now();
    auto next = now;
    for (int picture = 0; picture < 100; ++picture) {
      next = VDISPLAY::next_evdi_frame(next, now, delay);
      ASSERT_LE(next - now, 250ms);
      ASSERT_GE(next, now);
      now += 2ms;
    }
    // After a stall as well.
    EXPECT_LE(VDISPLAY::next_evdi_frame(next, next + 10s, delay) - (next + 10s), 250ms);
  }
}

TEST(HermesKmsRate, AFractionalRateIsKeptAsTheWholeOneTheDriverGets) {
  EXPECT_EQ(VDISPLAY::hermes_kms_rate_for_test(59940), 60000);
  EXPECT_EQ(VDISPLAY::hermes_kms_rate_for_test(119880), 120000);
  EXPECT_EQ(VDISPLAY::hermes_kms_rate_for_test(60000), 60000);

  // Not a driver, so it refuses the change: the display stays as it was.
  const int refusing = open("/dev/null", O_RDONLY | O_CLOEXEC);
  ASSERT_GE(refusing, 0);
  EXPECT_EQ(VDISPLAY::hermes_kms_rate_for_test(60000, refusing), 90000);
  close(refusing);
}

TEST_F(EvdiEvents, AFastGameDoesNotMakeTheCaptureSleepAfterIt) {
  const int fd = event();
  const auto name = "evdi-test-" + std::to_string(fd);
  run({fd});
  video::config_t config {};
  config.framerate = 10;
  const auto display = platf::kms_display(platf::mem_type_e::system, name, config);
  ASSERT_TRUE(display);
  const auto image = display->alloc_img();
  const auto buffer = VDISPLAY::getEvdiBuffer(name);
  // Far more pictures than the stream takes, and then none.
  std::jthread game {[&] {
    for (int picture = 0; picture < 60; ++picture) {
      std::this_thread::sleep_for(2ms);
      buffer->mark_updated();
    }
  }};
  auto last_picture = steady::now();
  std::optional<steady::duration> quiet;
  display->capture(
    [&](std::shared_ptr<platf::img_t> &&, bool captured) {
      if (captured) {
        last_picture = steady::now();
      } else if (buffer->frame_number() == 60) {
        quiet = steady::now() - last_picture;
      }
      return !quiet;
    },
    [&](std::shared_ptr<platf::img_t> &out) {
      out = image;
      return true;
    },
    nullptr
  );
  EXPECT_LT(*quiet, 1s);
}

TEST_F(EvdiEvents, ASizeAnEdidCannotHoldIsScaledDownInItsShape) {
  const int fd = event();
  const auto name = "evdi-test-" + std::to_string(fd);
  run({fd});
  const auto size = [&](int width, int height) {
    EXPECT_EQ(VDISPLAY::changeDisplaySettings(name.c_str(), width, height, 60000), 0);
    const auto buffer = VDISPLAY::getEvdiBuffer(name);
    return std::pair {buffer->width(), buffer->height()};
  };
  EXPECT_EQ(size(4095, 2160), (std::pair {4095u, 2160u}));
  EXPECT_EQ(size(5120, 1440), (std::pair {4080u, 1146u}));
  EXPECT_EQ(size(1440, 5120), (std::pair {1146u, 4080u}));
  EXPECT_EQ(size(7680, 4320), (std::pair {4080u, 2294u}));
}

namespace {
  struct timing_t {
    int width;
    int height;
    double refresh;
  };

  timing_t preferred_timing(const std::vector<unsigned char> &edid) {
    const auto *dtd = &edid[54];
    const int width = dtd[2] | (dtd[4] >> 4) << 8;
    const int height = dtd[5] | (dtd[7] >> 4) << 8;
    const int total = (width + (dtd[3] | (dtd[4] & 0xF) << 8)) * (height + (dtd[6] | (dtd[7] & 0xF) << 8));
    return {width, height, (dtd[0] | dtd[1] << 8) * 10000.0 / total};
  }
}  // namespace

TEST(EvdiEdid, ReducedBlankingKeepsTheRate) {
  for (const auto &[width, height, refresh] : {timing_t {1920, 1080, 60}, timing_t {3840, 2160, 60}, timing_t {3440, 1440, 120}, timing_t {2560, 1600, 144}}) {
    const auto timing = preferred_timing(VDISPLAY::evdi_edid_for_test(width, height, refresh));
    EXPECT_EQ(timing.width, width);
    EXPECT_EQ(timing.height, height);
    EXPECT_NEAR(timing.refresh, refresh, 0.01);
  }
  // The most the timing's clock allows.
  EXPECT_NEAR(preferred_timing(VDISPLAY::evdi_edid_for_test(3840, 2160, 120)).refresh, 72.8, 0.1);
}

TEST(EvdiEdid, ItOffersOnlyTheRequestedSize) {
  const auto edid = VDISPLAY::evdi_edid_for_test(3840, 2160, 60);
  ASSERT_EQ(edid.size(), 256);
  for (const int block : {0, 128}) {
    unsigned char sum = 0;
    for (int i = 0; i < 128; ++i) {
      sum += edid[block + i];
    }
    EXPECT_EQ(sum, 0);
  }
  const int timings = edid[130];
  int next = 4;
  while (next < timings) {
    constexpr int video_block = 2;
    EXPECT_NE(edid[128 + next] >> 5, video_block);
    next += 1 + (edid[128 + next] & 0x1F);
  }
  EXPECT_EQ(next, timings);
  for (int i = timings; i < 127; ++i) {
    EXPECT_EQ(edid[128 + i], 0);
  }
}

TEST(EvdiDevice, OneThatShowsAScreenIsNotTaken) {
  const auto root = std::filesystem::temp_directory_path() / ("hermes-evdi-" + std::to_string(::getpid()));
  const auto connector = [&](const std::string &name, const std::string &status) {
    std::filesystem::create_directories(root / name);
    std::ofstream(root / name / "status") << status << '\n';
  };
  connector("card0-DVI-I-1", "disconnected");
  connector("card1-DVI-I-2", "disconnected");
  connector("card10-DP-1", "connected");
  EXPECT_EQ(VDISPLAY::find_evdi_device_for_test(2, false, root), 0);
  connector("card0-DVI-I-1", "connected");
  EXPECT_EQ(VDISPLAY::find_evdi_device_for_test(2, false, root), 1);
  connector("card1-DVI-I-2", "connected");
  EXPECT_EQ(VDISPLAY::find_evdi_device_for_test(2, true, root), 2);
  EXPECT_EQ(VDISPLAY::find_evdi_device_for_test(2, false, root), -1);
  std::filesystem::remove_all(root);
}

TEST(EvdiBuffer, AFrameIsNotCountedWhileAWaiterHoldsTheMutex) {
  VDISPLAY::EvdiBuffer buffer {1, 1};
  // Stands for a waiter between its check and its sleep, when it has the mutex.
  buffer.begin_write();
  auto marked = std::async(std::launch::async, [&] {
    buffer.mark_updated();
  });
  std::this_thread::sleep_for(50ms);
  EXPECT_EQ(buffer.frame_number(), 0);
  buffer.end_write();
  marked.get();
  EXPECT_EQ(buffer.wait_for_update(0, 0ms), 1);
}
