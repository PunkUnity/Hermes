/**
 * @file tests/unit/test_hdr_luminance.cpp
 * @brief Test src/hdr_luminance.h.
 */
// local includes
#include "../tests_common.h"
#include "src/hdr_luminance.h"

namespace {
  using screen_t = video::hdr_luminance_t;

  std::optional<screen_t> parse(std::string_view max, std::string_view average = {}, std::string_view min = {}) {
    return video::parse_hdr_luminance(max, average, min);
  }
}  // namespace

TEST(HdrLuminance, ReadsWhatTheClientSends) {
  EXPECT_EQ(parse("1300", "800", "5"), (screen_t {1300, 5}));
  EXPECT_EQ(parse("600"), (screen_t {600, 0}));
  EXPECT_EQ(parse("600", "", "5"), (screen_t {600, 5}));
  EXPECT_EQ(parse("100", "100"), (screen_t {100, 0}));
  EXPECT_EQ(parse("10000", "10000", "1000000"), (screen_t {10000, 1000000}));
}

TEST(HdrLuminance, IgnoresAScreenWithoutAUsablePeak) {
  EXPECT_FALSE(parse(""));
  EXPECT_FALSE(parse("", "400", "5"));
  EXPECT_FALSE(parse("0", "0", "0"));
  EXPECT_FALSE(parse("99"));
  EXPECT_FALSE(parse("10001"));
}

TEST(HdrLuminance, OneMalformedPartVoidsAll) {
  using namespace std::literals;
  for (const auto bad : {" 600"sv, "600 "sv, "+600"sv, "-600"sv, "600.0"sv, "6e2"sv, "0x258"sv, "600;reboot"sv, "600\n"sv, "600\0"sv, "nan"sv, "4294967896"sv, "99999999999999999999999"sv}) {
    EXPECT_FALSE(parse(bad)) << bad;
    EXPECT_FALSE(parse("1000", bad)) << bad;
    EXPECT_FALSE(parse("1000", "", bad)) << bad;
  }
}

TEST(HdrLuminance, IgnoresPartsThatContradictEachOther) {
  EXPECT_FALSE(parse("500", "501"));
  EXPECT_FALSE(parse("100", "", "1000000"));  // Black as bright as white.
  EXPECT_FALSE(parse("100", "", "4294967295"));
}

TEST(HdrLuminance, LeavesOutWhatAnEdidCannotState) {
  EXPECT_EQ(parse("600", "0", "0"), (screen_t {600, 0}));
  EXPECT_EQ(parse("600", "", "60000"), (screen_t {600, 60000}));
  EXPECT_EQ(parse("600", "", "60001"), (screen_t {600, 0}));
}
