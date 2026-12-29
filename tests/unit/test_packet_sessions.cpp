/**
 * @file tests/unit/test_packet_sessions.cpp
 * @brief Packets that are still queued when their session ends.
 */
#include "../tests_common.h"

#include <chrono>
#include <future>
#include <src/packet_sessions.h>

using namespace std::literals;

namespace {
  struct session_t {
    int id;
  };
}  // namespace

TEST(PacketSessions, APacketFindsItsOwnSession) {
  stream::packet_sessions_t<session_t> sessions;
  session_t phone {1};
  session_t tv {2};
  auto *phone_key = sessions.add(phone);
  auto *tv_key = sessions.add(tv);

  EXPECT_EQ(sessions.use(phone_key).get(), &phone);
  EXPECT_EQ(sessions.use(tv_key).get(), &tv);
}

TEST(PacketSessions, APacketLeftOverFindsNothing) {
  stream::packet_sessions_t<session_t> sessions;
  session_t memory {1};
  auto *key = sessions.add(memory);
  sessions.remove(key);
  EXPECT_FALSE(sessions.use(key));

  // The next session can be at the same address.
  auto *next = sessions.add(memory);
  EXPECT_FALSE(sessions.use(key));
  EXPECT_TRUE(sessions.use(next));
}

TEST(PacketSessions, APacketWithoutASessionIsSkipped) {
  stream::packet_sessions_t<session_t> sessions;
  EXPECT_FALSE(sessions.use(nullptr));
  sessions.remove(nullptr);
}

TEST(PacketSessions, TheEndOfASessionWaitsForThePacketBeingSent) {
  stream::packet_sessions_t<session_t> sessions;
  session_t ending {1};
  session_t other {2};
  auto *key = sessions.add(ending);
  auto *other_key = sessions.add(other);

  std::future<void> removed;
  {
    const auto video = sessions.use(key);
    const auto audio = sessions.use(key);
    ASSERT_TRUE(video);
    ASSERT_TRUE(audio);

    removed = std::async(std::launch::async, [&]() {
      sessions.remove(key);
    });
    EXPECT_EQ(removed.wait_for(50ms), std::future_status::timeout);
    EXPECT_EQ(video.get(), &ending);

    // The other session's packets don't wait for it.
    EXPECT_TRUE(sessions.use(other_key));
  }
  EXPECT_EQ(removed.wait_for(10s), std::future_status::ready);
}
