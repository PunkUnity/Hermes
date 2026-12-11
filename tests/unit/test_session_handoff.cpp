/**
 * @file tests/unit/test_session_handoff.cpp
 * @brief When a pre-login Hermes tells its clients to reconnect, and what it sends.
 */
#include "../tests_common.h"

#include <src/session_handoff.h>

using namespace std::literals;

TEST(SessionHandoff, OnlyAServiceStartedWithNobodyLoggedInIsPreLogin) {
  using session_handoff::started_before_login;

  // The pre-login unit at boot: user manager, no display server, no session.
  EXPECT_TRUE(started_before_login(false, false, false));

  // Started from a terminal or over SSH.
  EXPECT_FALSE(started_before_login(true, false, false));
  // The Hermes of a desktop session.
  EXPECT_FALSE(started_before_login(false, true, true));
  EXPECT_FALSE(started_before_login(false, true, false));
  // gamescope-session publishes no display server, but the session exists.
  EXPECT_FALSE(started_before_login(false, false, true));
  // logind could not be asked.
  EXPECT_FALSE(started_before_login(false, false, std::nullopt));
}

TEST(SessionHandoff, OnlyAShutdownWithASessionNowPresentIsAHandoff) {
  using session_handoff::is_login_handoff;

  // Conflicts= stops the pre-login Hermes as the session's own starts.
  EXPECT_TRUE(is_login_handoff(true, true, true));

  // Stopped at the login screen, by hand or for an update.
  EXPECT_FALSE(is_login_handoff(true, true, false));
  // logind could not be asked: never make clients wait on a guess.
  EXPECT_FALSE(is_login_handoff(true, true, std::nullopt));
  // A stream ending without Hermes stopping, e.g. the app was closed.
  EXPECT_FALSE(is_login_handoff(true, false, true));
  // The Hermes of the session stopping at logout.
  EXPECT_FALSE(is_login_handoff(false, true, true));
}

TEST(SessionHandoff, PayloadIsVersionReasonAndLittleEndianSeconds) {
  EXPECT_EQ(session_handoff::control_message_type, 0x4800);
  EXPECT_EQ(
    session_handoff::encode(session_handoff::reason_e::login, 45s),
    (session_handoff::payload_t {1, 1, 45, 0})
  );
  EXPECT_EQ(
    session_handoff::encode(session_handoff::reason_e::login, 0x1234s),
    (session_handoff::payload_t {1, 1, 0x34, 0x12})
  );
  // Out of range windows clamp instead of wrapping around.
  EXPECT_EQ(
    session_handoff::encode(session_handoff::reason_e::login, 100000s),
    (session_handoff::payload_t {1, 1, 0xFF, 0xFF})
  );
  EXPECT_EQ(
    session_handoff::encode(session_handoff::reason_e::login, -5s),
    (session_handoff::payload_t {1, 1, 0, 0})
  );
}

TEST(SessionHandoff, AsksLogindOnlyWhenItCouldMatter) {
  int asked = 0;
  std::optional<bool> answer = true;
  const auto probe = [&]() {
    ++asked;
    return answer;
  };

  session_handoff::init(false, probe);
  EXPECT_FALSE(session_handoff::login_handoff_now(true));
  EXPECT_EQ(asked, 0);

  session_handoff::init(true, probe);
  EXPECT_FALSE(session_handoff::login_handoff_now(false));
  EXPECT_EQ(asked, 0);
  EXPECT_TRUE(session_handoff::login_handoff_now(true));
  EXPECT_EQ(asked, 1);

  answer = false;
  EXPECT_FALSE(session_handoff::login_handoff_now(true));
  answer = std::nullopt;
  EXPECT_FALSE(session_handoff::login_handoff_now(true));

  session_handoff::init(true, {});
  EXPECT_FALSE(session_handoff::login_handoff_now(true));

  session_handoff::init(false, {});
}
