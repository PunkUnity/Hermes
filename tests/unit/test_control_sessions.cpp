/**
 * @file tests/unit/test_control_sessions.cpp
 * @brief Sessions that join while the control thread ends.
 */
#include "../tests_common.h"

#include <src/control_sessions.h>

namespace {
  struct session_t {};
}  // namespace

TEST(ControlSessions, ClosingHandsOverTheSessionsThatAreLeft) {
  stream::control_sessions_t<session_t> sessions;
  session_t phone;
  session_t tv;
  ASSERT_TRUE(sessions.add(phone));
  ASSERT_TRUE(sessions.add(tv));

  EXPECT_EQ(sessions.close(), (std::vector<session_t *> {&phone, &tv}));
  EXPECT_TRUE(sessions.empty());
}

// Nothing would ever let it go, and the end of its stream would wait forever.
TEST(ControlSessions, ASessionThatComesTooLateIsRefused) {
  stream::control_sessions_t<session_t> sessions;
  sessions.close();

  session_t late;
  EXPECT_FALSE(sessions.add(late));
  EXPECT_TRUE(sessions.empty());
}
