/**
 * @file tests/unit/test_stream_end.cpp
 * @brief The end of a stream.
 */
#include "../tests_common.h"

#include <src/globals.h>
#include <src/rtsp.h>
#include <src/stream.h>
#include <system_error>

namespace {
  struct timers_t: task_pool_util::TaskPool {
    static std::size_t count(task_pool_util::TaskPool &pool) {
      return (pool.*(&timers_t::_timer_tasks)).size();
    }
  };
}  // namespace

// A client can quit the app while another one is still joining. The watchdog
// for that other session must not go off later and end the host.
TEST(StreamEnd, ASessionThatHasNotStartedLeavesNoWatchdogBehind) {
  rtsp_stream::launch_session_t launch {};
  launch.gcm_key.resize(16);
  launch.iv.resize(16);
  stream::config_t config {};
  const auto session = stream::session::alloc(config, launch);
  const auto timers = timers_t::count(task_pool);

  stream::session::stop(*session);
  EXPECT_THROW(stream::session::join(*session), std::system_error);

  EXPECT_EQ(timers_t::count(task_pool), timers);
}

// Hestia asks for it as soon as its first picture is there. A stream whose
// capture does not run yet must not hold the web server up.
TEST(StreamScreen, IsUnknownUntilTheCaptureRuns) {
  rtsp_stream::launch_session_t launch {};
  launch.gcm_key.resize(16);
  launch.iv.resize(16);
  stream::config_t config {};
  const auto session = stream::session::alloc(config, launch);

  EXPECT_FALSE(stream::session::screen_mode(*session));
  stream::session::stop(*session);
}
