/**
 * @file tests/unit/test_entry_handler.cpp
 * @brief Test src/entry_handler.*.
 */
#include "../tests_environment.h"
#include "../tests_log_checker.h"

#include <src/entry_handler.h>

namespace {
  class LifetimeTest: public ::testing::Test {
  protected:
    void SetUp() override {
      saved_exit_code = lifetime::desired_exit_code.exchange(0);
    }

    void TearDown() override {
      lifetime::desired_exit_code = saved_exit_code;
    }

    int saved_exit_code = 0;
  };
}  // namespace

TEST(EntryHandlerTests, LogPublisherDataTest) {
  // call log_publisher_data
  log_publisher_data();

  const auto log_file = SunshineEnvironment::log_path();
  ASSERT_TRUE(log_checker::line_starts_with(log_file, "Info: Package Publisher: "));
  ASSERT_TRUE(log_checker::line_starts_with(log_file, "Info: Publisher Website: "));
  ASSERT_TRUE(log_checker::line_starts_with(log_file, "Info: Get support: "));
}

TEST_F(LifetimeTest, FailureIsNotReportedAsACleanExit) {
  lifetime::mark_failed();
  EXPECT_EQ(lifetime::desired_exit_code.load(), 1);
}

TEST_F(LifetimeTest, FailureKeepsAnExitCodeThatWasAlreadyChosen) {
  lifetime::desired_exit_code = 7;
  lifetime::mark_failed();
  EXPECT_EQ(lifetime::desired_exit_code.load(), 7);
}
