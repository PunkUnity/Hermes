/**
 * @file tests/unit/test_process_session_route.cpp
 * @brief Test host-vs-independent session routing.
 */
#include "../tests_common.h"

#include <src/process.h>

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

TEST(ProcessSessionRoute, GamescopeBesideTheMonitorsNeedsWindowPlacement) {
  // KWin moves Gamescope's window onto the virtual display: extend stays extend.
  EXPECT_EQ(proc::effective_virtual_display_layout("extend", true, true), "extend");
  EXPECT_EQ(proc::effective_virtual_display_layout("detached", true, true), "detached");
  // Elsewhere the window stays on the primary monitor: mirror it instead.
  EXPECT_EQ(proc::effective_virtual_display_layout("extend", true, false), "mirror");
  EXPECT_EQ(proc::effective_virtual_display_layout("detached", true, false), "mirror");
  // Layouts that don't depend on placement, and apps that aren't Gamescope, keep theirs.
  EXPECT_EQ(proc::effective_virtual_display_layout("primary", true, false), "primary");
  EXPECT_EQ(proc::effective_virtual_display_layout("exclusive", true, false), "exclusive");
  EXPECT_EQ(proc::effective_virtual_display_layout("auto", true, false), "auto");
  EXPECT_EQ(proc::effective_virtual_display_layout("extend", false, false), "extend");
}

TEST(ProcessSessionRoute, RecognisesGamescopeApps) {
  proc::ctx_t app {};
  app.cmd = "hermes-gamescope-launch";
  EXPECT_TRUE(proc::app_opens_gamescope(app, "normal"));
  app.cmd = "gamescope -W 1920 -H 1080 -- steam";
  EXPECT_TRUE(proc::app_opens_gamescope(app, "normal"));
  app.cmd = "steam steam://open/bigpicture";
  EXPECT_FALSE(proc::app_opens_gamescope(app, "normal"));
  EXPECT_TRUE(proc::app_opens_gamescope(app, "gamescope"));
  app.cmd = "unterminated 'quote";
  EXPECT_FALSE(proc::app_opens_gamescope(app, "normal"));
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

namespace {
  proc::launch_host_t haven_like_host() {
    proc::launch_host_t host;
    host.isolated_sessions_enabled = true;
    host.isolation_method = "gamescope";
    host.desktop_login = false;
    return host;
  }

  bool blocks(const proc::launch_plan_t &plan) {
    for (const auto &issue : plan.issues) {
      if (issue.blocks) {
        return true;
      }
    }
    return false;
  }
}  // namespace

TEST(ProcessLaunchPlan, ADesktopWithTheClientsVirtualDisplayGetsKWinOfItsOwn) {
  proc::ctx_t app {};  // "Desktop": no command, no fixed layout.
  app.virtual_display_layout = "auto";
  rtsp_stream::launch_session_t request {};
  request.client_virtual_display = true;

  const auto plan = proc::plan_launch(app, request, haven_like_host());
  EXPECT_EQ(plan.route, proc::launch_route_e::kwin_virtual);
  EXPECT_FALSE(plan.needs_desktop_login);
  EXPECT_TRUE(plan.issues.empty());
}

TEST(ProcessLaunchPlan, AHostLayoutNeedsSomeoneLoggedIn) {
  proc::ctx_t app {};  // "Lutris": exclusive layout, programs to run.
  app.virtual_display = true;
  app.virtual_display_layout = "exclusive";
  app.detached = {"lutris"};
  rtsp_stream::launch_session_t request {};
  request.client_virtual_display = true;

  auto host = haven_like_host();
  auto plan = proc::plan_launch(app, request, host);
  EXPECT_EQ(plan.route, proc::launch_route_e::host_virtual_display);
  EXPECT_TRUE(plan.needs_desktop_login);
  ASSERT_EQ(plan.issues.size(), 1u);
  EXPECT_TRUE(plan.issues.front().blocks);

  host.desktop_login = true;
  plan = proc::plan_launch(app, request, host);
  EXPECT_TRUE(plan.issues.empty());

  // Unknown login state: no claim either way.
  host.desktop_login.reset();
  plan = proc::plan_launch(app, request, host);
  EXPECT_TRUE(plan.issues.empty());
}

TEST(ProcessLaunchPlan, WithoutAVirtualDisplayTheMonitorIsStreamed) {
  proc::ctx_t app {};
  rtsp_stream::launch_session_t request {};
  request.client_virtual_display = false;

  // Nothing to run: the login screen is streamed, which is how one logs in.
  auto plan = proc::plan_launch(app, request, haven_like_host());
  EXPECT_EQ(plan.route, proc::launch_route_e::physical_display);
  ASSERT_EQ(plan.issues.size(), 1u);
  EXPECT_FALSE(plan.issues.front().blocks);

  // Programs to run have no desktop to run in.
  app.detached = {"setsid steam steam://open/bigpicture"};
  plan = proc::plan_launch(app, request, haven_like_host());
  EXPECT_TRUE(plan.needs_desktop_login);
  EXPECT_TRUE(blocks(plan));
}

TEST(ProcessLaunchPlan, KWinVirtualAppsNeedNoLoginWhateverTheClientAsks) {
  proc::ctx_t app {};
  app.isolation_method = "kwin_virtual";
  app.cmd = "hermes-gamescope-launch";
  app.virtual_display_layout = "extend";
  for (const bool asked : {false, true}) {
    rtsp_stream::launch_session_t request {};
    request.client_virtual_display = asked;
    const auto plan = proc::plan_launch(app, request, haven_like_host());
    EXPECT_EQ(plan.route, proc::launch_route_e::kwin_virtual);
    EXPECT_FALSE(plan.needs_desktop_login);
    EXPECT_TRUE(plan.issues.empty());
  }
}

TEST(ProcessLaunchPlan, GamescopeOnItsOwnDisplayNeedsACommandAndHermesBuild) {
  proc::ctx_t app {};
  app.isolation_method = "gamescope";
  rtsp_stream::launch_session_t request {};
  request.client_virtual_display = true;

  auto host = haven_like_host();
  host.gamescope_own_display = true;
  auto plan = proc::plan_launch(app, request, host);
  EXPECT_EQ(plan.route, proc::launch_route_e::gamescope);
  EXPECT_TRUE(blocks(plan));  // No command.

  app.cmd = "steam -gamepadui";
  plan = proc::plan_launch(app, request, host);
  EXPECT_TRUE(plan.issues.empty());
  EXPECT_FALSE(plan.needs_desktop_login);

  host.gamescope_own_display = false;  // Stock Gamescope.
  plan = proc::plan_launch(app, request, host);
  EXPECT_TRUE(blocks(plan));
}

TEST(ProcessLaunchPlan, ReportsTheSameDecisionsALaunchMakes) {
  proc::ctx_t app {};
  app.force_virtual_display = true;
  app.virtual_display = true;
  app.force_scale_factor = true;
  app.scale_factor = 50;
  rtsp_stream::launch_session_t request {};
  request.client_virtual_display = false;
  request.client_scale_factor = 100;
  request.scale_factor = 100;

  const auto plan = proc::plan_launch(app, request, haven_like_host());
  const auto display = proc::decide_virtual_display(app, request, false);
  const auto scale = proc::decide_scale_factor(app, request, 100);
  EXPECT_EQ(plan.display.use, display.use);
  EXPECT_EQ(plan.display.source, proc::virtual_display_source_e::app_forced);
  EXPECT_EQ(plan.scale.percent, scale.percent);
  EXPECT_EQ(plan.scale.percent, 50);
}
