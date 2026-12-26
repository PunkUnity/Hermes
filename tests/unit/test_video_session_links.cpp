/**
 * @file tests/unit/test_video_session_links.cpp
 * @brief Adaptive bitrate requests and the cursor-in-video decision.
 */
#include "src/video_session_links.h"

#include <gtest/gtest.h>

#include <memory>
#include <vector>

using namespace std::chrono_literals;

namespace {
  constexpr auto settled = video::bitrate_link_t::RESTART_INTERVAL;

  video::cursor_link_t *same(const std::shared_ptr<video::cursor_link_t> &link) {
    return link.get();
  }

  std::shared_ptr<video::cursor_link_t> drawn_by_client() {
    auto link = std::make_shared<video::cursor_link_t>();
    link->burned_in.store(false);
    return link;
  }
}  // namespace

TEST(VideoBitrateLink, RestartsOnceTheEncoderHasSettled) {
  video::bitrate_link_t link;
  link.applied_kbps = 20'000;

  EXPECT_TRUE(link.request(12'000));
  EXPECT_EQ(link.take(20'000, settled), 12'000);
  EXPECT_EQ(link.take(20'000, settled), 0);
}

TEST(VideoBitrateLink, KeepsARequestPendingWhileTheEncoderIsFresh) {
  video::bitrate_link_t link;
  link.applied_kbps = 20'000;

  ASSERT_TRUE(link.request(12'000));
  EXPECT_EQ(link.take(20'000, settled - 1ms), 0);
  EXPECT_EQ(link.take(20'000, settled), 12'000);
}

TEST(VideoBitrateLink, TheLatestRequestWins) {
  video::bitrate_link_t link;
  link.applied_kbps = 20'000;

  ASSERT_TRUE(link.request(12'000));
  ASSERT_TRUE(link.request(8'000));
  EXPECT_EQ(link.take(20'000, settled), 8'000);
}

TEST(VideoBitrateLink, IgnoresDuplicates) {
  video::bitrate_link_t link;
  link.applied_kbps = 20'000;

  EXPECT_FALSE(link.request(20'000));
  EXPECT_TRUE(link.request(12'000));
  EXPECT_FALSE(link.request(12'000));
  EXPECT_EQ(link.take(20'000, settled), 12'000);
}

TEST(VideoBitrateLink, KeepsARequestMadeWhileTheEncoderReopens) {
  video::bitrate_link_t link;
  link.applied_kbps = 20'000;

  // The encoding loop took 12 Mbps and is opening the encoder; 20 Mbps is
  // still the published rate when the client asks to go back to it.
  ASSERT_TRUE(link.request(12'000));
  ASSERT_EQ(link.take(20'000, settled), 12'000);
  link.request(20'000);
  link.applied_kbps = 12'000;
  EXPECT_EQ(link.take(12'000, settled), 20'000);
}

TEST(VideoBitrateLink, AskingForTheRateInEffectCancelsAPendingRequest) {
  video::bitrate_link_t link;
  link.applied_kbps = 20'000;

  ASSERT_TRUE(link.request(12'000));
  EXPECT_FALSE(link.request(20'000));
  EXPECT_EQ(link.take(20'000, settled), 0);
}

TEST(VideoBitrateLink, DropsARequestForTheRateTheEncoderAlreadyRuns) {
  video::bitrate_link_t link;
  link.applied_kbps = 20'000;

  // The encoder restarted at 12 Mbps but has not published it yet.
  ASSERT_TRUE(link.request(12'000));
  EXPECT_EQ(link.take(12'000, settled), 0);
}

TEST(VideoCursorLink, KeepsTheCursorInVideoUntilTheWatcherDropsIt) {
  std::vector sessions {std::make_shared<video::cursor_link_t>()};
  EXPECT_TRUE(video::update_cursor_in_video(true, sessions, same));

  sessions.front()->burned_in = false;
  EXPECT_FALSE(video::update_cursor_in_video(true, sessions, same));
}

TEST(VideoCursorLink, ALegacyClientKeepsTheCursorInVideoForEveryone) {
  std::vector sessions {drawn_by_client(), std::shared_ptr<video::cursor_link_t> {}};
  EXPECT_TRUE(video::update_cursor_in_video(true, sessions, same));

  sessions.pop_back();
  EXPECT_FALSE(video::update_cursor_in_video(true, sessions, same));
}

TEST(VideoCursorLink, TellsASessionWhenAnotherOneNeedsTheCursor) {
  std::vector sessions {drawn_by_client(), std::shared_ptr<video::cursor_link_t> {}};
  video::update_cursor_in_video(true, sessions, same);
  EXPECT_TRUE(sessions.front()->needed_by_others);

  // Its own flag is not another session's need.
  sessions.pop_back();
  sessions.front()->burned_in = true;
  video::update_cursor_in_video(true, sessions, same);
  EXPECT_FALSE(sessions.front()->needed_by_others);

  // Two that need it need it for each other, too.
  sessions.push_back(std::make_shared<video::cursor_link_t>());
  video::update_cursor_in_video(true, sessions, same);
  EXPECT_TRUE(sessions.front()->needed_by_others);
  EXPECT_TRUE(sessions.back()->needed_by_others);

  sessions.front()->burned_in = false;
  video::update_cursor_in_video(true, sessions, same);
  EXPECT_TRUE(sessions.front()->needed_by_others);
  EXPECT_FALSE(sessions.back()->needed_by_others);
}

TEST(VideoCursorLink, SessionsStartingTogetherDoNotWaitForEachOther) {
  std::vector sessions {std::make_shared<video::cursor_link_t>(), std::make_shared<video::cursor_link_t>()};
  ASSERT_TRUE(video::update_cursor_in_video(true, sessions, same));

  // Each is held back by the other, but both have their channel.
  EXPECT_FALSE(sessions.front()->client_may_draw(true));
  EXPECT_FALSE(sessions.back()->client_may_draw(true));

  EXPECT_FALSE(video::update_cursor_in_video(true, sessions, same));
  EXPECT_TRUE(sessions.front()->client_may_draw(true));
  EXPECT_TRUE(sessions.back()->client_may_draw(true));
}

TEST(VideoCursorLink, AClientDoesNotDrawWithoutAChannel) {
  video::cursor_link_t link;
  EXPECT_FALSE(link.client_may_draw(false));
  link.needed_by_others = true;
  EXPECT_FALSE(link.client_may_draw(false));
  EXPECT_TRUE(link.burned_in);
}

TEST(VideoCursorLink, AFailedChannelPutsTheCursorBack) {
  std::vector sessions {drawn_by_client(), drawn_by_client()};
  ASSERT_FALSE(video::update_cursor_in_video(true, sessions, same));

  sessions.back()->burned_in = true;
  EXPECT_TRUE(video::update_cursor_in_video(true, sessions, same));
}

TEST(VideoCursorLink, FollowsTheHostSettingWithoutClients) {
  const std::vector<std::shared_ptr<video::cursor_link_t>> none;
  EXPECT_TRUE(video::update_cursor_in_video(true, none, same));
  EXPECT_FALSE(video::update_cursor_in_video(false, none, same));
  EXPECT_FALSE(video::update_cursor_in_video(false, std::vector {drawn_by_client()}, same));
}

TEST(VideoCursorLink, RemembersTheCapturedDisplay) {
  video::cursor_link_t link;
  EXPECT_TRUE(link.get_captured_display().empty());
  link.set_captured_display("HERMES-1");
  EXPECT_EQ(link.get_captured_display(), "HERMES-1");
}
