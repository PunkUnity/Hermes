/**
 * @file tests/unit/platform/test_publish.cpp
 * @brief Test the mDNS publication in src/platform/linux/publish.cpp.
 */
#include "../../tests_common.h"

#include <string>
#include <vector>

namespace platf::publish {
  std::vector<std::string> publish_across_restart_for_test();
}  // namespace platf::publish

TEST(Publish, TheHostIsPublishedAgainWhenTheAvahiDaemonComesBack) {
  EXPECT_EQ(
    platf::publish::publish_across_restart_for_test(),
    (std::vector<std::string> {"waiting client", "group", "commit", "free client", "waiting client", "group", "commit"})
  );
}
