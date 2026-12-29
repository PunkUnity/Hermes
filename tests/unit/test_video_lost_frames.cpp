/**
 * @file tests/unit/test_video_lost_frames.cpp
 * @brief How an encode session answers a client that lost frames.
 */
#include "../tests_common.h"

#include <memory>
#include <src/config.h>
#include <src/video.h>
#include <utility>

namespace video {
  bool vaapi_intra_refresh_requested(const config_t &config);
  std::unique_ptr<encode_session_t> make_encode_session(platf::display_t *disp, const encoder_t &encoder, const config_t &config, int width, int height, std::unique_ptr<platf::encode_device_t> encode_device);
  int encode(int64_t frame_nr, encode_session_t &session, safe::mail_raw_t::queue_t<packet_t> &packets, void *channel_data, std::optional<std::chrono::steady_clock::time_point> frame_timestamp);
}  // namespace video

namespace {
  struct blank_display_t: platf::display_t {
    platf::capture_e capture(const push_captured_image_cb_t &, const pull_free_image_cb_t &, bool *) override {
      return platf::capture_e::error;
    }

    std::shared_ptr<platf::img_t> alloc_img() override {
      return {};
    }

    int dummy_img(platf::img_t *) override {
      return -1;
    }
  };
}  // namespace

// The rows AV1 refreshes still need the entropy tables of the lost frame.
TEST(VaapiIntraRefresh, IsNotUsedForAv1) {
  const auto configured = std::exchange(config::video.vaapi.intra_refresh, true);
  const auto restore = util::fail_guard([&]() {
    config::video.vaapi.intra_refresh = configured;
  });

  video::config_t config {};
  config.videoFormat = 0;
  EXPECT_TRUE(video::vaapi_intra_refresh_requested(config));
  config.videoFormat = 1;
  EXPECT_TRUE(video::vaapi_intra_refresh_requested(config));
  config.videoFormat = 2;
  EXPECT_FALSE(video::vaapi_intra_refresh_requested(config));

  config::video.vaapi.intra_refresh = false;
  config.videoFormat = 1;
  EXPECT_FALSE(video::vaapi_intra_refresh_requested(config));
}

TEST(LostFrames, OneKeyFrameAnswersTheRepeatedRequests) {
  const auto capabilities = video::software.h264.capabilities;
  const auto restore = util::fail_guard([&]() {
    video::software.h264.capabilities = capabilities;
  });
  video::software.h264.capabilities.set();

  video::config_t config {};
  config.width = 320;
  config.height = 180;
  config.framerate = 60;
  config.encodingFramerate = 60000;
  config.bitrate = 1000;
  config.slicesPerFrame = 1;
  config.encoderCscMode = 2;

  auto device = std::make_unique<platf::avcodec_encode_device_t>();
  device->colorspace = video::colorspace_from_client_config(config, false);
  blank_display_t display;
  auto session = video::make_encode_session(&display, video::software, config, config.width, config.height, std::move(device));
  ASSERT_TRUE(session);

  const auto mail = std::make_shared<safe::mail_raw_t>();
  auto packets = mail->queue<video::packet_t>(mail::video_packets);
  const auto encodes_key_frame = [&](int64_t frame) {
    EXPECT_EQ(video::encode(frame, *session, packets, nullptr, {}), 0);
    EXPECT_TRUE(packets->peek());
    const auto packet = packets->pop();
    EXPECT_EQ(packet->frame_index(), frame);
    session->request_normal_frame();
    return packet->is_idr();
  };

  ASSERT_TRUE(encodes_key_frame(1));
  ASSERT_FALSE(encodes_key_frame(2));
  ASSERT_FALSE(encodes_key_frame(3));

  // Frame 2 is lost, and frame 4 goes out as a key frame.
  ASSERT_TRUE(session->invalidate_ref_frames(2, 2));
  session->request_idr_frame();
  ASSERT_TRUE(encodes_key_frame(4));

  // The client drops frame 3 and asks again before it sees frame 4.
  EXPECT_FALSE(session->invalidate_ref_frames(2, 3));
  EXPECT_FALSE(encodes_key_frame(5));

  // It lost the key frame as well, so it needs another.
  EXPECT_TRUE(session->invalidate_ref_frames(2, 4));
  EXPECT_TRUE(session->invalidate_ref_frames(2, 5));
}
