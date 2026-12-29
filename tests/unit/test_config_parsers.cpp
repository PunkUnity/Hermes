/**
 * @file tests/unit/test_config_parsers.cpp
 * @brief Small value parsers used when reading hermes.conf.
 */
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "../tests_common.h"

#include <src/config.h>
#include <src/utility.h>

namespace config {
  void list_prep_cmd_f(std::unordered_map<std::string, std::string> &vars, const std::string &name, std::vector<prep_cmd_t> &input);
  void list_server_cmd_f(std::unordered_map<std::string, std::string> &vars, const std::string &name, std::vector<server_cmd_t> &input);
  void map_int_int_f(std::unordered_map<std::string, std::string> &vars, const std::string &name, std::unordered_map<int, int> &input);

  namespace dd {
    video_t::dd_t::mode_remapping_t mode_remapping_from_view(std::string_view value);
  }
}  // namespace config

namespace {
  bool parse_bool(std::string value) {
    return config::to_bool(value);
  }
}  // namespace

TEST(ConfigParserTests, BooleansIgnoreCase) {
  for (const auto *value : {"true", "True", "TRUE", "yes", "YES", "Enabled", "ENABLE", "On", "1"}) {
    EXPECT_TRUE(parse_bool(value)) << value;
  }
  for (const auto *value : {"false", "False", "NO", "Off", "disabled", "0", ""}) {
    EXPECT_FALSE(parse_bool(value)) << value;
  }
}

TEST(ConfigParserTests, FecPercentageAcceptsZeroToDisableFec) {
  EXPECT_EQ(config::fec_percentage_range.first, 0);
  EXPECT_EQ(config::fec_percentage_range.second, 255);
}

TEST(ConfigParserTests, HexDecodesWithinTheTargetSize) {
  EXPECT_EQ(util::from_hex<std::uint32_t>("12345678"), 0x12345678U);
  EXPECT_EQ(util::from_hex<std::uint32_t>("ff"), 0xffU);
  EXPECT_EQ(util::from_hex<std::uint32_t>("FfEe"), 0xffeeU);
}

TEST(ConfigParserTests, HexWithOddDigitsReadsALeadingZero) {
  EXPECT_EQ(util::from_hex<std::uint32_t>("abc"), 0xabcU);
  EXPECT_EQ(util::from_hex<std::uint32_t>("1"), 0x1U);
}

TEST(ConfigParserTests, HexLongerThanTheTargetKeepsTheLowBytes) {
  // A value such as "0x123456789abcdef0" in an integer option used to write
  // past the decoder's buffer.
  EXPECT_EQ(util::from_hex<std::uint32_t>("123456789abcdef0"), 0x9abcdef0U);
  EXPECT_EQ(util::from_hex<std::uint8_t>("123456789abcdef0123456789abcdef0"), 0xf0U);
  const auto bytes = util::from_hex<std::array<std::uint8_t, 2>>("00112233", true);
  EXPECT_EQ(bytes[0], 0x22);
  EXPECT_EQ(bytes[1], 0x33);
}

TEST(ConfigParserTests, AStringInAListKeepsHashesAndBrackets) {
  const std::string commands = R"([{"do":"led '#ff0000' ]","undo":"echo \"[#\" [[","elevated":false}])";
  auto vars = config::parse_config("global_prep_cmd = " + commands + "\nport = 48000\n");
  EXPECT_EQ(vars["global_prep_cmd"], commands);
  EXPECT_EQ(vars["port"], "48000");

  std::vector<config::prep_cmd_t> parsed;
  config::list_prep_cmd_f(vars, "global_prep_cmd", parsed);
  ASSERT_EQ(parsed.size(), 1U);
  EXPECT_EQ(parsed[0].do_cmd, "led '#ff0000' ]");
  EXPECT_EQ(parsed[0].undo_cmd, "echo \"[#\" [[");
}

TEST(ConfigParserTests, CommentsStillEndWhereTheyDid) {
  auto vars = config::parse_config(
    "sunshine_name = Den # the big one\n"
    "keybindings = [ # 24\" monitor\n  0x10, 0xA0, # shift\n  0x11, 0xA2 ]\n"
    "sw_tune = [a\"b] # not a string\n"
    "port = 48000\n"
  );
  EXPECT_EQ(vars["sunshine_name"], "Den ");
  EXPECT_EQ(vars["keybindings"], "[ \n  0x10, 0xA0, \n  0x11, 0xA2 ]");
  EXPECT_EQ(vars["sw_tune"], "[a\"b]");
  EXPECT_EQ(vars["port"], "48000");
}

TEST(ConfigParserTests, BrokenJsonIsLeftOutInsteadOfEndingHermes) {
  std::unordered_map<std::string, std::string> vars {{"prep", R"([{"do":"led )"}, {"server", "[{]"}};
  std::vector<config::prep_cmd_t> prep_commands;
  std::vector<config::server_cmd_t> server_commands;
  EXPECT_NO_THROW(config::list_prep_cmd_f(vars, "prep", prep_commands));
  EXPECT_NO_THROW(config::list_server_cmd_f(vars, "server", server_commands));
  EXPECT_TRUE(prep_commands.empty());
  EXPECT_TRUE(server_commands.empty());

  EXPECT_NO_THROW(config::dd::mode_remapping_from_view("{"));
  const auto partial = config::dd::mode_remapping_from_view(R"({"mixed":[{"requested_fps":"60"}]})");
  EXPECT_EQ(partial.mixed.size(), 1U);
  EXPECT_TRUE(partial.resolution_only.empty());
}

TEST(ConfigParserTests, AKeyBindingReplacesTheDefault) {
  std::unordered_map<std::string, std::string> vars {{"keybindings", "[0x10, 0xA1, 0x41, 0x42]"}};
  std::unordered_map<int, int> bindings {{0x10, 0xA0}, {0x11, 0xA2}};
  config::map_int_int_f(vars, "keybindings", bindings);
  EXPECT_EQ(bindings, (std::unordered_map<int, int> {{0x10, 0xA1}, {0x11, 0xA2}, {0x41, 0x42}}));
}
