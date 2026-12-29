/**
 * @file tests/unit/platform/test_kwin_input.cpp
 * @brief Pointer scaling and pens on a private KWin desktop.
 */
#include "../../tests_common.h"

#include <moonlight-common-c/src/Limelight.h>
#include <src/platform/linux/input/kwin_input.h>
#include <src/platform/linux/kwin_session.h>

TEST(KwinInput, AFractionalScaleUsesTheLogicalSize) {
  // KWin at 150 %: wl_output can only say 2.
  platf::kwin::output_t output {.width = 1920, .height = 1080, .scale = 2, .logical_width = 1280, .logical_height = 720};
  EXPECT_DOUBLE_EQ(1920 * output.logical_per_pixel_x(), 1280);
  EXPECT_DOUBLE_EQ(1080 * output.logical_per_pixel_y(), 720);

  output.logical_width = output.logical_height = 0;
  EXPECT_DOUBLE_EQ(output.logical_per_pixel_x(), 0.5);
  EXPECT_DOUBLE_EQ(output.logical_per_pixel_y(), 0.5);
}

TEST(KwinInput, APenTouchesWithAPointOfItsOwn) {
  for (const auto event : {LI_TOUCH_EVENT_DOWN, LI_TOUCH_EVENT_MOVE, LI_TOUCH_EVENT_UP, LI_TOUCH_EVENT_CANCEL}) {
    const auto touch = platf::kwin_input::pen_as_touch({.eventType = static_cast<std::uint8_t>(event), .x = 0.25f, .y = 0.75f});
    ASSERT_TRUE(touch);
    EXPECT_EQ(touch->eventType, event);
    EXPECT_EQ(touch->pointerId, platf::kwin_input::PEN_TOUCH_ID);
    EXPECT_EQ(touch->x, 0.25f);
    EXPECT_EQ(touch->y, 0.75f);
  }
  // Must not lift the client's fingers.
  const auto touch = platf::kwin_input::pen_as_touch({.eventType = LI_TOUCH_EVENT_CANCEL_ALL});
  ASSERT_TRUE(touch);
  EXPECT_EQ(touch->eventType, LI_TOUCH_EVENT_CANCEL);

  for (const auto event : {LI_TOUCH_EVENT_HOVER, LI_TOUCH_EVENT_HOVER_LEAVE, LI_TOUCH_EVENT_BUTTON_ONLY}) {
    EXPECT_FALSE(platf::kwin_input::pen_as_touch({.eventType = static_cast<std::uint8_t>(event)}));
  }
}
