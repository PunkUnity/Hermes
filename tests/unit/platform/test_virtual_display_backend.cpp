/**
 * @file tests/unit/platform/test_virtual_display_backend.cpp
 * @brief Test virtual_display_backend resolution in src/platform/linux/virtual_display_backend.h.
 *
 * `auto` moves hosts between backends on what is installed, so every
 * combination of "Hermes-KMS ready", "EVDI ready", an explicit choice and the
 * environment override is a row here.
 */
#include "../../tests_common.h"

#include <src/platform/linux/virtual_display_backend.h>

namespace selection = VDISPLAY::backend_selection;

namespace {

  selection::facts_t host(bool kms_ready, bool evdi_ready) {
    selection::facts_t facts;
    facts.hermes_kms_ready = kms_ready;
    facts.evdi_ready = evdi_ready;
    if (!kms_ready) {
      facts.hermes_kms_problem = "Hermes-KMS is installed but not loaded";
    }
    if (!evdi_ready) {
      facts.evdi_problem = "libevdi is not installed";
    }
    return facts;
  }

}  // namespace

TEST(VirtualDisplayBackendSelection, AutoPrefersAReadyHermesKms) {
  const auto chosen = selection::select("auto", host(true, true));
  EXPECT_EQ(chosen.backend, selection::backend_e::hermes_kms);
  EXPECT_TRUE(chosen.automatic);

  EXPECT_EQ(selection::select("auto", host(true, false)).backend, selection::backend_e::hermes_kms);
}

TEST(VirtualDisplayBackendSelection, AutoFallsBackToEvdiAndSaysWhy) {
  const auto chosen = selection::select("auto", host(false, true));
  EXPECT_EQ(chosen.backend, selection::backend_e::evdi);
  EXPECT_TRUE(chosen.automatic);
  EXPECT_NE(chosen.reason.find("not loaded"), std::string::npos) << chosen.reason;
}

TEST(VirtualDisplayBackendSelection, AutoWithNothingReadyIsNone) {
  const auto chosen = selection::select("auto", host(false, false));
  EXPECT_EQ(chosen.backend, selection::backend_e::none);
  EXPECT_TRUE(chosen.automatic);
  EXPECT_NE(chosen.reason.find("not loaded"), std::string::npos) << chosen.reason;
  EXPECT_NE(chosen.reason.find("libevdi"), std::string::npos) << chosen.reason;
}

TEST(VirtualDisplayBackendSelection, ExplicitValuesIgnoreWhatIsInstalled) {
  // Named means named: hermes_kms with no driver stays hermes_kms, so the
  // readiness report can say what is missing instead of moving the host.
  for (const bool kms : {false, true}) {
    for (const bool evdi : {false, true}) {
      const auto facts = host(kms, evdi);
      EXPECT_EQ(selection::select("hermes_kms", facts).backend, selection::backend_e::hermes_kms);
      EXPECT_EQ(selection::select("evdi", facts).backend, selection::backend_e::evdi);
      EXPECT_EQ(selection::select("none", facts).backend, selection::backend_e::none);
      EXPECT_FALSE(selection::select("hermes_kms", facts).automatic);
      EXPECT_FALSE(selection::select("evdi", facts).automatic);
      EXPECT_FALSE(selection::select("none", facts).automatic);
    }
  }
}

TEST(VirtualDisplayBackendSelection, NormalizeKeepsTheOldHeadlessSpelling) {
  EXPECT_EQ(selection::normalize("headless"), std::optional<std::string_view> {"none"});
  EXPECT_EQ(selection::normalize("auto"), std::optional<std::string_view> {"auto"});
  EXPECT_FALSE(selection::normalize("kms").has_value());
  EXPECT_FALSE(selection::normalize("").has_value());
}

TEST(VirtualDisplayBackendSelection, EnvironmentOverridesTheConfiguration) {
  const auto requested = selection::requested("auto", "evdi");
  EXPECT_EQ(requested.value, "evdi");
  EXPECT_TRUE(requested.from_environment);
  EXPECT_TRUE(requested.ignored_environment.empty());

  // The kill switch works in both directions and against an explicit value.
  EXPECT_EQ(selection::requested("hermes_kms", "none").value, "none");
  EXPECT_EQ(selection::requested("evdi", "auto").value, "auto");
  EXPECT_EQ(selection::requested("evdi", "headless").value, "none");

  // Resolved through the same rules as the file.
  EXPECT_EQ(selection::select(selection::requested("auto", "evdi").value, host(true, true)).backend,
            selection::backend_e::evdi);
}

TEST(VirtualDisplayBackendSelection, UnsetOrInvalidEnvironmentLeavesTheConfiguration) {
  const auto unset = selection::requested("hermes_kms", nullptr);
  EXPECT_EQ(unset.value, "hermes_kms");
  EXPECT_FALSE(unset.from_environment);

  const auto empty = selection::requested("evdi", "");
  EXPECT_EQ(empty.value, "evdi");
  EXPECT_FALSE(empty.from_environment);
  EXPECT_TRUE(empty.ignored_environment.empty());

  const auto invalid = selection::requested("auto", "kms");
  EXPECT_EQ(invalid.value, "auto");
  EXPECT_FALSE(invalid.from_environment);
  EXPECT_EQ(invalid.ignored_environment, "kms");
}

TEST(VirtualDisplayBackendSelection, OnlyAutoOnHermesKmsFallsBackToEvdiPerSession) {
  // auto picked Hermes-KMS and EVDI is there: a session whose output never
  // came up may retry on EVDI.
  EXPECT_TRUE(selection::session_may_fall_back_to_evdi(selection::select("auto", host(true, true)), true));
  // Nothing to fall back to.
  EXPECT_FALSE(selection::session_may_fall_back_to_evdi(selection::select("auto", host(true, false)), false));
  // Named hermes_kms means stay on Hermes-KMS, even with EVDI installed.
  EXPECT_FALSE(selection::session_may_fall_back_to_evdi(selection::select("hermes_kms", host(true, true)), true));
  // Already on EVDI, or on nothing: there is no Hermes-KMS session to rescue.
  EXPECT_FALSE(selection::session_may_fall_back_to_evdi(selection::select("auto", host(false, true)), true));
  EXPECT_FALSE(selection::session_may_fall_back_to_evdi(selection::select("evdi", host(true, true)), true));
  EXPECT_FALSE(selection::session_may_fall_back_to_evdi(selection::select("none", host(true, true)), true));
}

TEST(VirtualDisplayBackendSelection, KeysAreTheSettingValues) {
  EXPECT_EQ(selection::key(selection::backend_e::hermes_kms), "hermes_kms");
  EXPECT_EQ(selection::key(selection::backend_e::evdi), "evdi");
  EXPECT_EQ(selection::key(selection::backend_e::none), "none");
}
