/**
 * @file tests/unit/platform/test_wayland_capture_failures.cpp
 * @brief Test how long the capture waits while the compositor refuses frames.
 */
#include "../../tests_common.h"

#ifdef HERMES_BUILD_WAYLAND

  #include <chrono>
  #include <src/platform/linux/wayland.h>

using namespace std::literals;

TEST(WaylandCaptureFailures, WaitOnlyFromTheSecondInARow) {
  wl::capture_failures_t failures;
  std::chrono::steady_clock::time_point now {1h};

  EXPECT_EQ(failures.next_pause(now), 0ms);
  EXPECT_EQ(failures.next_pause(now += 20ms), 100ms);
  EXPECT_EQ(failures.next_pause(now += 120ms), 200ms);
  for (int i = 0; i < 50; ++i) {
    failures.next_pause(now += 400ms);
  }
  EXPECT_EQ(failures.next_pause(now += 400ms), 400ms);

  failures.clear();
  EXPECT_EQ(failures.next_pause(now += 20ms), 0ms);
  // One long after the last is not part of the same series.
  EXPECT_EQ(failures.next_pause(now += 10s), 0ms);
}

#endif  // HERMES_BUILD_WAYLAND
