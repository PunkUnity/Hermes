/**
 * @file tests/unit/test_process_session_route.cpp
 * @brief Test host-vs-independent session routing.
 */
#include "../tests_common.h"

#include <filesystem>
#include <fstream>
#include <src/config.h>
#include <src/hdr_notice.h>
#include <src/nvhttp.h>
#include <src/process.h>
#include <string>
#include <unistd.h>

TEST(ProcessSessionRoute, VirtualDisplayRequestIsExplicitPolicy) {
  proc::ctx_t app {};
  rtsp_stream::launch_session_t launch {};

  EXPECT_FALSE(proc::launch_requests_virtual_display(app, launch, false));

  app.virtual_display = true;
  EXPECT_TRUE(proc::launch_requests_virtual_display(app, launch, false));

  app.virtual_display = false;
  launch.virtual_display = true;
  EXPECT_TRUE(proc::launch_requests_virtual_display(app, launch, false));

  launch.virtual_display = false;
  EXPECT_TRUE(proc::launch_requests_virtual_display(app, launch, true));
}

TEST(ProcessSessionRoute, ClientChoiceWinsUnlessTheAppForcesIt) {
  proc::ctx_t app {};
  rtsp_stream::launch_session_t launch {};
  app.virtual_display = true;

  // The app's setting is the default for a client that states nothing.
  auto decision = proc::decide_virtual_display(app, launch, false);
  EXPECT_TRUE(decision.use);
  EXPECT_EQ(decision.source, proc::virtual_display_source_e::default_rule);

  // A stated "off" is honoured over the app's default.
  launch.client_virtual_display = false;
  decision = proc::decide_virtual_display(app, launch, false);
  EXPECT_FALSE(decision.use);
  EXPECT_EQ(decision.source, proc::virtual_display_source_e::client);

  // Forced, the app's setting wins, either way.
  app.force_virtual_display = true;
  decision = proc::decide_virtual_display(app, launch, false);
  EXPECT_TRUE(decision.use);
  EXPECT_EQ(decision.source, proc::virtual_display_source_e::app_forced);

  app.virtual_display = false;
  launch.client_virtual_display = true;
  decision = proc::decide_virtual_display(app, launch, false);
  EXPECT_FALSE(decision.use);
  EXPECT_EQ(decision.source, proc::virtual_display_source_e::app_forced);

  // A headless host has nothing else to stream.
  decision = proc::decide_virtual_display(app, launch, true);
  EXPECT_TRUE(decision.use);
  EXPECT_EQ(decision.source, proc::virtual_display_source_e::headless);
}

TEST(ProcessSessionRoute, ClientScaleWinsUnlessTheAppForcesIt) {
  proc::ctx_t app {};
  rtsp_stream::launch_session_t launch {};
  app.scale_factor = 100;

  // Nothing sent and nothing set: the host default.
  auto scale = proc::decide_scale_factor(app, launch, 125);
  EXPECT_EQ(scale.percent, 125);
  EXPECT_EQ(scale.source, proc::scale_factor_source_e::host_default);

  // The app's own scale beats the host default when the client sends none.
  app.scale_factor = 150;
  scale = proc::decide_scale_factor(app, launch, 125);
  EXPECT_EQ(scale.percent, 150);
  EXPECT_EQ(scale.source, proc::scale_factor_source_e::app);

  // A scale the client sent wins over both, 100 included.
  launch.client_scale_factor = 100;
  scale = proc::decide_scale_factor(app, launch, 125);
  EXPECT_EQ(scale.percent, 100);
  EXPECT_EQ(scale.source, proc::scale_factor_source_e::client);

  // Forced, the app's scale wins.
  app.force_scale_factor = true;
  scale = proc::decide_scale_factor(app, launch, 125);
  EXPECT_EQ(scale.percent, 150);
  EXPECT_EQ(scale.source, proc::scale_factor_source_e::app_forced);
}

namespace {
  class VirtualDisplayMode: public testing::Test {
  protected:
    void SetUp() override {
      config::video.double_refreshrate = false;
      config::video.default_scale_factor = 100;
      app.scale_factor = 100;
      launch.width = 1920;
      launch.height = 1080;
      launch.fps = 60000;
    }

    void TearDown() override {
      config::video.double_refreshrate = saved_double;
      config::video.default_scale_factor = saved_scale;
    }

    void expect(uint32_t width, uint32_t height, int fps) {
      const auto mode = proc::virtual_display_mode(app, launch);
      EXPECT_EQ(mode.width, width);
      EXPECT_EQ(mode.height, height);
      EXPECT_EQ(mode.fps, fps);
    }

    proc::ctx_t app {};
    rtsp_stream::launch_session_t launch {};
    const bool saved_double = config::video.double_refreshrate;
    const int saved_scale = config::video.default_scale_factor;
  };
}  // namespace

TEST_F(VirtualDisplayMode, IsWhatTheClientAskedForByDefault) {
  expect(1920, 1080, 60000);
  launch.width = 1365;  // Only a scaled size is made even.
  launch.fps = 90;
  expect(1365, 1080, 90000);
  launch.width = launch.height = launch.fps = 0;
  expect(1920, 1080, 60000);
}

TEST_F(VirtualDisplayMode, HasTheScaleAndTheDoubledRefreshRate) {
  config::video.double_refreshrate = true;
  expect(1920, 1080, 120000);
  launch.client_scale_factor = 150;
  expect(2880, 1620, 120000);
  launch.width = 1366;
  launch.height = 769;
  expect(2048, 1152, 120000);
}

TEST(DisplayRefreshRate, StopsAtTheDriversLimit) {
  EXPECT_EQ(proc::display_refresh_rate(120000, true, 240), 240000);
  EXPECT_EQ(proc::display_refresh_rate(144000, true, 240), 240000);
  // The driver refuses anything faster, and then there is no display at all.
  EXPECT_EQ(proc::display_refresh_rate(300000, true, 240), 240000);
  EXPECT_EQ(proc::display_refresh_rate(360000, false, 240), 240000);
  EXPECT_EQ(proc::display_refresh_rate(59940, false, 240), 59940);
  EXPECT_EQ(proc::display_refresh_rate(360000, false, 0), 360000);
  EXPECT_EQ(proc::display_refresh_rate(144000, true, 0), 288000);
}

TEST_F(VirtualDisplayMode, IsTheSameWhenTheAppIsResumed) {
  config::video.double_refreshrate = true;
  launch.client_scale_factor = 150;
  const auto mode = proc::proc.resumed_display_mode(launch);
  EXPECT_EQ(mode.width, 2880u);
  EXPECT_EQ(mode.height, 1620u);
  EXPECT_EQ(mode.fps, 120000);
  // A display for this client alone is scaled from these afterwards.
  EXPECT_EQ(launch.width, 1920);
  EXPECT_EQ(launch.height, 1080);
}

TEST(PreparedScaleFactor, IsReadByAResumeAndKeptForTheNextLaunch) {
  const std::string client = "prepared-scale-test";
  EXPECT_FALSE(nvhttp::prepared_scale_factor(client));
  EXPECT_FALSE(nvhttp::prepared_virtual_display(client));
  nvhttp::store_hestia_session_prepare(client, {.virtual_display = false, .scale_factor = 100});
  EXPECT_EQ(nvhttp::prepared_scale_factor(client), 100);
  EXPECT_EQ(nvhttp::prepared_virtual_display(client), false);
  EXPECT_TRUE(nvhttp::take_hestia_session_prepare(client));
  EXPECT_FALSE(nvhttp::prepared_scale_factor(client));
}

TEST(ProcessHdrSetting, OffWinsOverTheClient) {
  for (const bool asked : {false, true}) {
    proc::ctx_t app {};
    rtsp_stream::launch_session_t launch {};
    launch.enable_hdr = asked;
    proc::apply_hdr_setting(app, launch);
    EXPECT_EQ(launch.enable_hdr, asked);
    EXPECT_FALSE(launch.force_sdr);

    app.hdr = "off";
    proc::apply_hdr_setting(app, launch);
    EXPECT_FALSE(launch.enable_hdr);
    EXPECT_TRUE(launch.force_sdr);
  }
}

TEST(ProcessHdrSetting, AResumeTakesTheHdrOfItsDetachedDesktop) {
  for (const bool desktop : {false, true}) {
    for (const bool asked : {false, true}) {
      rtsp_stream::launch_session_t launch {};
      launch.enable_hdr = asked;
      proc::follow_detached_hdr(desktop, launch);
      EXPECT_EQ(launch.enable_hdr, desktop && asked);
      // A client that asked for HDR may only have a 10-bit format.
      EXPECT_EQ(launch.force_sdr, !desktop && asked);
    }
  }
}

TEST(HdrNotice, GivesOneReasonAndTheMostSpecificFirst) {
  EXPECT_TRUE(hdr_notice::reason({}).empty());
  EXPECT_NE(hdr_notice::reason({.started_in_sdr = true}).find("started in SDR"), std::string_view::npos);
  EXPECT_NE(hdr_notice::reason({.evdi_display = true, .started_in_sdr = true}).find("Hermes-KMS"), std::string_view::npos);
  EXPECT_NE(hdr_notice::reason({.hyprland_display = true}).find("Hyprland"), std::string_view::npos);
  EXPECT_FALSE(hdr_notice::stream_is_sdr({.started_in_sdr = true}));
  EXPECT_TRUE(hdr_notice::stream_is_sdr({.started_in_sdr = true, .own_session = true}));
  EXPECT_TRUE(hdr_notice::stream_is_sdr({.hyprland_display = true}));
  EXPECT_NE(hdr_notice::reason({.sdr_desktop = true, .evdi_display = true}).find("private desktop"), std::string_view::npos);
  EXPECT_NE(hdr_notice::reason({.app_is_sdr = true, .sdr_desktop = true}).find("set to SDR"), std::string_view::npos);
}

TEST(ProcessHdrSetting, NothingRunningCanBeResumed) {
  EXPECT_FALSE(proc::proc.running_app("1", "client"));
  EXPECT_FALSE(proc::proc.running_app("0", "client"));
}

TEST(ProcessSessionRoute, DisabledCapabilityAlwaysUsesHost) {
  proc::ctx_t app {};
  app.isolation_method = "kwin_virtual";

  EXPECT_EQ(
    proc::resolve_session_route(app, false, true),
    proc::session_route_e::shared
  );
}

TEST(ProcessSessionRoute, SharedAlwaysUsesHost) {
  proc::ctx_t app {};
  app.host_session = true;

  EXPECT_EQ(
    proc::resolve_session_route(app, true, true),
    proc::session_route_e::shared
  );
}

TEST(ProcessSessionRoute, AutoWithoutVirtualDisplayRequestUsesHost) {
  proc::ctx_t app {};
  app.isolation_method = "default";

  EXPECT_EQ(
    proc::resolve_session_route(app, true, false),
    proc::session_route_e::shared
  );
}

TEST(ProcessSessionRoute, ExplicitDesktopForcesIsolatedDesktop) {
  proc::ctx_t app {};
  app.isolation_method = "kwin_virtual";

  EXPECT_EQ(
    proc::resolve_session_route(app, true, false),
    proc::session_route_e::isolated_desktop
  );
}

TEST(ProcessSessionRoute, ExplicitDesktopWithVirtualDisplayIsIsolated) {
  proc::ctx_t app {};
  app.isolation_method = "kwin_virtual";

  EXPECT_EQ(
    proc::resolve_session_route(app, true, true),
    proc::session_route_e::isolated_desktop
  );
}

TEST(ProcessSessionRoute, ExplicitApplicationWithVirtualDisplayIsIsolated) {
  proc::ctx_t app {};
  app.isolation_method = "gamescope";
  app.cmd = "game";

  EXPECT_EQ(
    proc::resolve_session_route(app, true, true),
    proc::session_route_e::isolated_application
  );
}

TEST(ProcessSessionRoute, DetachedLayoutFollowsGlobalMethod) {
  proc::ctx_t desktop {};
  desktop.isolation_method = "default";
  desktop.virtual_display_layout = "detached";

  EXPECT_EQ(
    proc::resolve_session_route(desktop, true, true),
    proc::session_route_e::isolated_desktop
  );

  proc::ctx_t application {};
  application.isolation_method = "default";
  application.virtual_display_layout = "detached";
  application.cmd = "game";

  EXPECT_EQ(
    proc::resolve_session_route(application, true, true),
    proc::session_route_e::isolated_application
  );
}

TEST(ProcessSessionRoute, GlobalGamescopeRunsCommandsAndLeavesDesktopsToKWin) {
  proc::ctx_t game {};
  game.isolation_method = "default";
  game.cmd = "game";

  EXPECT_EQ(
    proc::resolve_session_route(game, true, true, "gamescope"),
    proc::session_route_e::isolated_application
  );

  proc::ctx_t desktop {};
  desktop.isolation_method = "default";

  EXPECT_EQ(
    proc::resolve_session_route(desktop, true, true, "gamescope"),
    proc::session_route_e::isolated_desktop
  );
}

TEST(ProcessSessionRoute, GlobalKWinRunsCommandsInTheDesktop) {
  proc::ctx_t game {};
  game.isolation_method = "default";
  game.virtual_display_layout = "auto";
  game.cmd = "game";

  EXPECT_EQ(
    proc::resolve_session_route(game, true, true, "kwin_virtual"),
    proc::session_route_e::isolated_desktop
  );
}

TEST(ProcessSessionRoute, GlobalMethodNeedsAVirtualDisplayRequest) {
  proc::ctx_t app {};
  app.isolation_method = "default";
  app.cmd = "game";

  EXPECT_EQ(
    proc::resolve_session_route(app, true, false, "gamescope"),
    proc::session_route_e::shared
  );
}

TEST(ProcessSessionRoute, GlobalMethodLeavesHostLayoutsOnTheHost) {
  for (const char *layout : {"extend", "mirror", "exclusive"}) {
    proc::ctx_t app {};
    app.isolation_method = "default";
    app.virtual_display_layout = layout;
    app.cmd = "game";

    EXPECT_EQ(
      proc::resolve_session_route(app, true, true, "gamescope"),
      proc::session_route_e::shared
    ) << layout;
  }
}

TEST(ProcessSessionRoute, AppMethodOverridesGlobalMethod) {
  proc::ctx_t app {};
  app.cmd = "game";

  app.isolation_method = "kwin_virtual";
  EXPECT_EQ(
    proc::resolve_session_route(app, true, true, "gamescope"),
    proc::session_route_e::isolated_desktop
  );

  app.isolation_method = "gamescope";
  EXPECT_EQ(
    proc::resolve_session_route(app, true, true, "kwin_virtual"),
    proc::session_route_e::isolated_application
  );
}

TEST(ProcessSessionRoute, HostSessionOverridesEveryMethod) {
  proc::ctx_t app {};
  app.host_session = true;
  app.cmd = "game";

  for (const char *method : {"default", "gamescope", "kwin_virtual"}) {
    app.isolation_method = method;
    EXPECT_EQ(
      proc::resolve_session_route(app, true, true, "kwin_virtual"),
      proc::session_route_e::shared
    ) << method;
  }
}

TEST(ProcessSessionRoute, GlobalMethodNeedsIsolatedSessionsEnabled) {
  proc::ctx_t app {};
  app.isolation_method = "default";
  app.cmd = "game";

  EXPECT_EQ(
    proc::resolve_session_route(app, false, true, "gamescope"),
    proc::session_route_e::shared
  );
}

TEST(ProcessSessionRoute, MigrationRenamesSessionType) {
  nlohmann::json tree = {{"apps", {
    {{"name", "a"}, {"session-type", "shared"}},
    {{"name", "b"}, {"session-type", "application"}},
    {{"name", "c"}, {"session-type", "desktop"}},
    {{"name", "d"}, {"session-type", "auto"}},
    {{"name", "e"}},
    {{"name", "Detached Desktop"}, {"uuid", DETACHED_DESKTOP_UUID}, {"session-type", "desktop"}},
    {{"name", "Detached Desktop"}, {"uuid", "mine"}},
  }}};

  proc::migration_v7(tree);

  const auto &apps = tree["apps"];
  EXPECT_FALSE(apps[0].contains("isolation-method"));
  EXPECT_EQ(apps[0]["host-session"], true);
  EXPECT_EQ(apps[1]["isolation-method"], "gamescope");
  EXPECT_EQ(apps[2]["isolation-method"], "kwin_virtual");
  EXPECT_FALSE(apps[3].contains("isolation-method"));
  EXPECT_FALSE(apps[4].contains("isolation-method"));
  EXPECT_EQ(apps[5]["name"], "Desktop (KWin virtual)");
  EXPECT_EQ(apps[6]["name"], "Detached Desktop");
  for (const auto &app : apps) {
    EXPECT_FALSE(app.contains("session-type"));
  }
  EXPECT_EQ(tree["version"], 7);
}

TEST(ProcessSessionRoute, OnlyADisplayThatTakesAnotherModeKeepsTheAppUndisturbed) {
  const auto saved_video = config::video;
  const auto saved_file = config::stream.file_apps;
  const auto file = std::filesystem::temp_directory_path() / ("hermes-modes-" + std::to_string(::getpid()) + ".json");
  std::ofstream {file} << R"({"version": 7, "env": {}, "apps": [
    {"name": "Host", "uuid": "host", "cmd": "true", "host-session": true},
    {"name": "Game", "uuid": "game", "cmd": "true", "isolation-method": "gamescope"},
    {"name": "Desk", "uuid": "desk", "isolation-method": "kwin_virtual"}
  ]})";
  config::stream.file_apps = file.string();
  config::video.virtual_display_backend = "hermes_kms";
  config::video.hermes_kms_isolated_sessions = true;
  proc::refresh(config::stream.file_apps);

  const auto answer = [](const std::string &name) {
    for (const auto &app : proc::proc.get_apps()) {
      if (app.name == name) {
        return nvhttp::describe_applied_settings(app.id, {}, true, 100, true)["on_disconnect"].get<std::string>();
      }
    }
    return std::string {"no such app"};
  };
  config::video.hermes_kms_session_compositor = "plasma";
  EXPECT_EQ(answer("Host"), "keeps_app");
  EXPECT_EQ(answer("Game"), "disturbs_app");
  EXPECT_EQ(answer("Desk"), "keeps_app");
  config::video.hermes_kms_session_compositor = "weston";
  EXPECT_EQ(answer("Desk"), "disturbs_app");

  config::video = saved_video;
  config::stream.file_apps = saved_file;
  std::filesystem::remove(file);
}

TEST(ProcessSessionRoute, OnlyAnAppThatNothingHappensToSurvivesADisconnect) {
  proc::ctx_t app {};
  crypto::named_cert_t device {};
  app.allow_client_commands = true;
  device.allow_client_commands = true;
  EXPECT_STREQ(proc::on_disconnect(app, device), "keeps_app");

  // Only the pause half of a state command runs when the stream ends.
  app.state_cmds.emplace_back(std::string {"on-resume"}, std::string {}, false);
  EXPECT_STREQ(proc::on_disconnect(app, device), "keeps_app");
  app.state_cmds.emplace_back(std::string {}, std::string {"systemctl suspend"}, false);
  EXPECT_STREQ(proc::on_disconnect(app, device), "runs_commands");
  app.state_cmds.clear();

  device.undo_cmds.emplace_back();
  EXPECT_STREQ(proc::on_disconnect(app, device), "runs_commands");
  app.allow_client_commands = false;
  EXPECT_STREQ(proc::on_disconnect(app, device), "keeps_app");

  app.terminate_on_pause = true;
  EXPECT_STREQ(proc::on_disconnect(app, device), "ends_app");
}

TEST(ProcessSessionRoute, TheDevicesDisplayModeOverrideWinsOverAPreparedMode) {
  const nvhttp::hestia_session_prepare_t prepare {
    .virtual_display = true,
    .width = 2560,
    .height = 1440,
    .fps = 144,
    .hdr = true,
    .scale_factor = 125,
    .launch_mode = "gamescope",
  };
  rtsp_stream::launch_session_t session {};
  crypto::named_cert_t device {};
  nvhttp::apply_hestia_session_prepare(session, prepare, device);
  EXPECT_EQ(session.width, 2560);
  EXPECT_EQ(session.height, 1440);
  EXPECT_EQ(session.fps, 144000);

  device.display_mode = "1920x1080x60";
  session.width = 1920;
  session.height = 1080;
  session.fps = 60000;
  nvhttp::apply_hestia_session_prepare(session, prepare, device);
  EXPECT_EQ(session.width, 1920);
  EXPECT_EQ(session.height, 1080);
  EXPECT_EQ(session.fps, 60000);
  EXPECT_TRUE(session.enable_hdr);
  EXPECT_TRUE(session.virtual_display);
  EXPECT_EQ(session.scale_factor, 125);
  EXPECT_EQ(session.launch_mode, "gamescope");
}

TEST(ProcessSessionRoute, ADevicesCommandsRunOnlyWhenItMayRunThem) {
  crypto::named_cert_t device {};
  device.do_cmds.emplace_back();
  device.undo_cmds.emplace_back();
  const nvhttp::args_t args {{"rikey", "00112233445566778899aabbccddeeff"}, {"rikeyid", "1"}};

  device.allow_client_commands = false;
  auto session = nvhttp::make_launch_session(false, false, args, &device);
  EXPECT_TRUE(session->client_do_cmds.empty());
  EXPECT_TRUE(session->client_undo_cmds.empty());

  device.allow_client_commands = true;
  session = nvhttp::make_launch_session(false, false, args, &device);
  EXPECT_EQ(session->client_do_cmds.size(), 1);
  EXPECT_EQ(session->client_undo_cmds.size(), 1);
}
