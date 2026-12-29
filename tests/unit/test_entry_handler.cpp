/**
 * @file tests/unit/test_entry_handler.cpp
 * @brief Test src/entry_handler.*.
 */
#include "../tests_environment.h"
#include "../tests_log_checker.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <src/config.h>
#include <src/entry_handler.h>
#include <src/video.h>
#include <string>
#include <tuple>
#include <utility>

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

TEST_F(LifetimeTest, HelpIsACleanExit) {
  char program[] = "hermes";
  char argument[] = "--help";
  char *argv[] = {program, argument, nullptr};

  EXPECT_NE(config::parse(2, argv), 0);
  EXPECT_EQ(lifetime::desired_exit_code.load(), 0);
}

TEST_F(LifetimeTest, BadCommandLineIsNotReportedAsACleanExit) {
  char program[] = "hermes";
  char argument[] = "-x";
  char *argv[] = {program, argument, nullptr};

  EXPECT_NE(config::parse(2, argv), 0);
  EXPECT_EQ(lifetime::desired_exit_code.load(), 1);
}

TEST_F(LifetimeTest, UnusableConfigurationIsNotReportedAsACleanExit) {
  // A folder that does not exist: the default apps.json cannot be copied there
  const auto folder = std::filesystem::path {::testing::TempDir()} / "hermes-no-such-folder";
  std::filesystem::remove_all(folder);
  const auto saved_config_file = std::exchange(config::sunshine.config_file, (folder / "hermes.conf").string());
  const auto saved_file_apps = std::exchange(config::stream.file_apps, (folder / "apps.json").string());

  char program[] = "hermes";
  char *argv[] = {program, nullptr};
  const int result = config::parse(1, argv);

  config::sunshine.config_file = saved_config_file;
  config::stream.file_apps = saved_file_apps;

  EXPECT_NE(result, 0);
  EXPECT_EQ(lifetime::desired_exit_code.load(), 1);
}

TEST_F(LifetimeTest, ReadingTheConfigurationLeavesTheUsersLoginAlone) {
  // A second Hermes reads its configuration before it finds the first one running.
  const auto folder = std::filesystem::path {::testing::TempDir()} / "hermes-config-only";
  const auto pairing = folder / "hermes-kms" / "kwin-session";
  std::filesystem::remove_all(folder);
  std::filesystem::create_directories(pairing.parent_path());
  std::ofstream {pairing} << "enabled\n";
  std::ofstream {folder / "apps.json"} << "{}";

  platf::appdata();  // Remembers its folder at the first call, which must not be this one.
  const char *config_home = std::getenv("XDG_CONFIG_HOME");
  const auto saved_config_home = config_home ? std::optional<std::string> {config_home} : std::nullopt;
  const auto saved = std::make_tuple(config::video, config::audio, config::stream, config::nvhttp, config::input, config::sunshine, config::modified_config_settings, video::active_hevc_mode, video::active_av1_mode);
  ::setenv("XDG_CONFIG_HOME", folder.c_str(), 1);
  config::stream.file_apps = (folder / "apps.json").string();

  char program[] = "hermes";
  auto config_file = (folder / "hermes.conf").string();
  char *argv[] = {program, config_file.data(), nullptr};
  const int result = config::parse(2, argv);
  const auto pairing_after = config::plasma_gpu_pairing_switch();

  std::tie(config::video, config::audio, config::stream, config::nvhttp, config::input, config::sunshine, config::modified_config_settings, video::active_hevc_mode, video::active_av1_mode) = saved;
  if (saved_config_home) {
    ::setenv("XDG_CONFIG_HOME", saved_config_home->c_str(), 1);
  } else {
    ::unsetenv("XDG_CONFIG_HOME");
  }
  std::filesystem::remove_all(folder);

  EXPECT_EQ(result, 0);
  EXPECT_EQ(pairing_after, true);
}

TEST(CommandTest, VersionIsPrintedOnTheTerminal) {
  // The log is not started for it: that would move a running Hermes' log aside.
  ::testing::internal::CaptureStdout();
  EXPECT_EQ(args::version(), 0);
  EXPECT_NE(::testing::internal::GetCapturedStdout().find(" version: "), std::string::npos);
}

TEST(CommandTest, CredentialsWithoutBothValuesOnlyPrintTheHelp) {
  char *argv[] = {nullptr};
  ::testing::internal::CaptureStdout();
  args::creds("hermes", 0, argv);
  EXPECT_NE(::testing::internal::GetCapturedStdout().find("--creds"), std::string::npos);
}

TEST(CommandTest, CredentialsThatCannotBeSavedAreAFailure) {
  const auto file = std::filesystem::path {::testing::TempDir()} / "hermes-no-such-folder" / "state.json";
  std::filesystem::remove_all(file.parent_path());
  const auto saved = std::exchange(config::sunshine.credentials_file, file.string());
  char username[] = "ozzy";
  char password[] = "hunter2";
  char *argv[] = {username, password, nullptr};
  const int result = args::creds("hermes", 2, argv);
  config::sunshine.credentials_file = saved;
  EXPECT_NE(result, 0);
}
