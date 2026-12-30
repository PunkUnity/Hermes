/**
 * @file tests/unit/test_confighttp.cpp
 * @brief Test src/confighttp.* helpers.
 */
#include "../tests_common.h"

#include <algorithm>
#include <boost/asio/ip/address.hpp>
#include <src/config.h>
#include <src/confighttp.h>
#include <src/network.h>
#include <stdexcept>
#include <unordered_map>

TEST(StreamInfoTest, TheScreenIsNullWithoutAModeAndAnUnknownRateIsZero) {
  EXPECT_TRUE(confighttp::describe_screen(std::nullopt).is_null());
  EXPECT_EQ(
    confighttp::describe_screen(platf::screen_mode_t {2560, 1440, 60}),
    (nlohmann::json {{"width", 2560}, {"height", 1440}, {"refresh_hz", 60}})
  );
  EXPECT_EQ(confighttp::describe_screen(platf::screen_mode_t {1920, 1080, 0}).at("refresh_hz"), 0);
}

TEST(ConfigFileTextTest, WhatIsSavedReadsBackTheSame) {
  const auto commands = nlohmann::json::array({nlohmann::json::object({{"do", "led '#ff0000' ]"}, {"undo", "[ \"x\" #"}, {"elevated", false}})});
  const auto text = confighttp::config_file_text(nlohmann::json::object({
    {"sunshine_name", "  Den "},
    {"hestia_browser_webtransport_keys", "[04ab, 04cd] \t"},
    {"adapter_name", "   "},
    {"global_prep_cmd", commands},
    {"key_repeat_frequency", 30.5},
    {"port", 48000},
    {"ds5_inputtino_randomize_mac", "disabled"},
    {"audio_sink", ""},
    {"output_name", nullptr},
  }));
  const auto vars = config::parse_config(text);
  EXPECT_EQ(vars.size(), 6U);
  EXPECT_EQ(vars.at("sunshine_name"), "Den");
  EXPECT_EQ(vars.at("hestia_browser_webtransport_keys"), "[04ab, 04cd]");
  EXPECT_EQ(nlohmann::json::parse(vars.at("global_prep_cmd")), commands);
  EXPECT_EQ(vars.at("key_repeat_frequency"), "30.5");
  EXPECT_EQ(vars.at("port"), "48000");
  EXPECT_EQ(vars.at("virtualhid_randomize_mac"), "disabled");
}

TEST(ConfigFileTextTest, AValueTheFileCannotHoldIsRefused) {
  for (const auto *value : {"Den #2", "#2", "[Den", "[Den] PC", "Den\nport = 1"}) {
    EXPECT_THROW(confighttp::config_file_text(nlohmann::json::object({{"sunshine_name", value}})), std::runtime_error) << value;
  }
}

TEST(GameModeLocalTokenOriginTest, AllowsOnlyPcAndLanAddresses) {
  EXPECT_TRUE(confighttp::local_api_token_origin_allowed("127.0.0.1"));
  EXPECT_TRUE(confighttp::local_api_token_origin_allowed("::1"));
  EXPECT_TRUE(confighttp::local_api_token_origin_allowed("192.168.1.25"));
  EXPECT_TRUE(confighttp::local_api_token_origin_allowed("10.23.45.67"));
  EXPECT_TRUE(confighttp::local_api_token_origin_allowed("fd12:3456:789a::1"));
  EXPECT_TRUE(confighttp::local_api_token_origin_allowed("fe80::1"));

  EXPECT_FALSE(confighttp::local_api_token_origin_allowed("8.8.8.8"));
  EXPECT_FALSE(confighttp::local_api_token_origin_allowed("2001:4860:4860::8888"));
  EXPECT_FALSE(confighttp::local_api_token_origin_allowed("not-an-address"));
}

TEST(GameModeLocalTokenOriginTest, RefusesPublicAddressesOnTheHostsOwnSubnet) {
  // A neighbour on a public subnet this host is attached to counts as LAN for
  // the Web UI, but it is still not a private network.
  for (const auto &link : net::interface_addresses()) {
    const auto bits = static_cast<unsigned>(link.address.size() * 8);
    if (link.prefix == 0 || link.prefix >= bits) {
      continue;
    }
    auto neighbour = link.address;
    neighbour.bytes[link.address.size() - 1] ^= 1;
    std::string text;
    if (link.address.v6) {
      boost::asio::ip::address_v6::bytes_type bytes;
      std::copy_n(neighbour.bytes.begin(), bytes.size(), bytes.begin());
      text = boost::asio::ip::make_address_v6(bytes).to_string();
    } else {
      boost::asio::ip::address_v4::bytes_type bytes;
      std::copy_n(neighbour.bytes.begin(), bytes.size(), bytes.begin());
      text = boost::asio::ip::make_address_v4(bytes).to_string();
    }
    if (net::from_address_ranges(text) != net::WAN) {
      continue;
    }
    EXPECT_EQ(net::from_address(text), net::LAN) << text;
    EXPECT_FALSE(confighttp::local_api_token_origin_allowed(text)) << text;
    return;
  }
  GTEST_SKIP() << "no interface on a public subnet";
}

// The preflight aggregation reads platform-derived state (encoder probe result,
// virtual-display backend, session environment), so initialize the platform.
struct PreflightTest: PlatformTestSuite {};

TEST_F(PreflightTest, ShapeIsWellFormed) {
  const auto preflight = confighttp::hestia_preflight_json();

  ASSERT_TRUE(preflight.contains("ready"));
  ASSERT_TRUE(preflight["ready"].is_boolean());

  ASSERT_TRUE(preflight.contains("checks"));
  ASSERT_TRUE(preflight["checks"].is_array());
  ASSERT_FALSE(preflight["checks"].empty());

  bool any_fail = false;
  for (const auto &check : preflight["checks"]) {
    ASSERT_TRUE(check.contains("id"));
    ASSERT_TRUE(check["id"].is_string());
    ASSERT_FALSE(check["id"].get<std::string>().empty());

    ASSERT_TRUE(check.contains("status"));
    const auto status = check.value("status", std::string {});
    ASSERT_TRUE(status == "ok" || status == "warn" || status == "fail")
      << "unexpected status: " << status;
    if (status == "fail") {
      any_fail = true;
    }

    ASSERT_TRUE(check.contains("message"));
    ASSERT_TRUE(check["message"].is_string());
    ASSERT_FALSE(check["message"].get<std::string>().empty());
  }

  // `ready` must be the negation of "any check failed".
  ASSERT_EQ(preflight["ready"].get<bool>(), !any_fail);
}

// The config response reports host state (virtual-display readiness, whether
// the streaming ports are free), so the platform has to be up.
struct ConfigResponseTest: PlatformTestSuite {};

TEST_F(ConfigResponseTest, AConfigFileCannotReplaceAComputedField) {
  // The reported bug: saveConfig() persists whatever the Web UI posts back, and
  // the config page posts the whole response - so streamPorts ended up in
  // hermes.conf. The merge then overwrote the array with the string the config
  // parser produces, `"[]"` passed the `|| []` guard because it is truthy, and
  // the home page died calling .filter on it.
  auto response = confighttp::computed_config_json();
  ASSERT_TRUE(response["streamPorts"].is_array());

  const std::unordered_map<std::string, std::string> file_values {
    {"streamPorts", "[]"},
    {"version", "not-a-version"},
    {"virtual_display_backend", "hermes_kms"},
  };
  confighttp::overlay_config_file(response, file_values);

  EXPECT_TRUE(response["streamPorts"].is_array()) << "a config file replaced a structured field with a string";
  EXPECT_EQ(response["version"], PROJECT_VERSION);
  // A real setting still comes from the file, which is the whole point of the merge.
  EXPECT_EQ(response["virtual_display_backend"], "hermes_kms");
}

TEST_F(ConfigResponseTest, EveryComputedFieldIsRegisteredAsOne) {
  // Two places have to agree about which keys are server-computed: the config
  // parser, which would otherwise warn about each as an unrecognized option,
  // and the merge above, which must not let a file overwrite one. A field added
  // to the response and forgotten here is the shape the bug had.
  // Held in a named object: items() only refers to the JSON it was called on,
  // and a temporary in the range expression is gone before the first iteration.
  const auto response = confighttp::computed_config_json();
  for (const auto &[name, _] : response.items()) {
    EXPECT_TRUE(config::server_computed_keys().contains(name))
      << '\'' << name << "' is computed for the config response but is not in "
      << "config::server_computed_keys(), so a hermes.conf key of that name would "
      << "overwrite it and the config parser would report it as unrecognized";
  }
}
