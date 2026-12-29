/**
 * @file tests/unit/test_local_api.cpp
 * @brief Test tools/hermes-local-api.h, which the tray and Game Mode use.
 */
// test imports
#include "../tests_common.h"

// standard imports
#include <cstdlib>
#include <map>
#include <optional>
#include <string>

// local imports
#include <tools/hermes-local-api.h>

TEST(LocalApiTest, DoesNotUseTheProxyOfTheEnvironment) {
  std::map<std::string, std::optional<std::string>> previous;
  for (const char *name : {"https_proxy", "no_proxy", "NO_PROXY"}) {
    const char *value = std::getenv(name);
    previous[name] = value ? std::optional<std::string> {value} : std::nullopt;
    ::unsetenv(name);
  }
  // curl refuses this address itself, so no request leaves the test.
  ::setenv("https_proxy", "http://[broken", 1);
  const auto result = hermes::local_api::Api {1}.get("/", "token");
  for (const auto &[name, value] : previous) {
    if (value) {
      ::setenv(name.c_str(), value->c_str(), 1);
    } else {
      ::unsetenv(name.c_str());
    }
  }

  EXPECT_FALSE(result.ok);
  EXPECT_NE(result.error, curl_easy_strerror(CURLE_COULDNT_RESOLVE_PROXY));
}
