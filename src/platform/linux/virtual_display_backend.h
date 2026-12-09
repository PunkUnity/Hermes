/**
 * @file src/platform/linux/virtual_display_backend.h
 * @brief Which virtual-display device backend a host uses, decided from the
 *        setting, the environment override and what is installed.
 *
 * Kept free of any probing so every combination - Hermes-KMS ready or not,
 * EVDI ready or not, an override set or malformed, an explicit choice - is a
 * test row rather than a machine somebody has to own. The caller observes the
 * host and hands the observations in.
 */
#pragma once

// standard includes
#include <optional>
#include <string>
#include <string_view>

namespace VDISPLAY::backend_selection {

  /** Environment variable that overrides `virtual_display_backend`. */
  inline constexpr std::string_view environment_variable = "HERMES_VIRTUAL_DISPLAY_BACKEND";

  /**
   * @brief A device backend a host can end up on.
   *
   * Hyprland's headless output is not one of these: the compositor, not the
   * setting, decides that, and it is handled before this selection is asked.
   */
  enum class backend_e {
    none,
    evdi,
    hermes_kms,
  };

  /** The setting's value for @p backend, which is also how logs and the API name it. */
  inline std::string_view key(backend_e backend) {
    switch (backend) {
      case backend_e::hermes_kms:
        return "hermes_kms";
      case backend_e::evdi:
        return "evdi";
      case backend_e::none:
        break;
    }
    return "none";
  }

  /**
   * @brief The canonical spelling of a setting value, or nothing if it is not one.
   *
   * `headless` is the container image's older word for `none` and is still read.
   */
  inline std::optional<std::string_view> normalize(std::string_view value) {
    if (value == "auto" || value == "evdi" || value == "hermes_kms" || value == "none") {
      return value;
    }
    if (value == "headless") {
      return std::string_view {"none"};
    }
    return std::nullopt;
  }

  struct requested_t {
    /// auto, evdi, hermes_kms or none.
    std::string value;
    /// The value came from the environment variable, not the configuration.
    bool from_environment {false};
    /// The environment variable was set to something that is not a backend, so
    /// it was ignored; empty when it was unset or used.
    std::string ignored_environment;
  };

  /**
   * @brief What the host was asked to use.
   *
   * The environment variable is the support kill switch: it wins over the
   * configuration file so a host can be moved off a backend without editing
   * a file the web UI rewrites. An unusable value is reported, never guessed at.
   *
   * @param configured The configuration's value, already validated.
   * @param environment The variable's value, or nullptr when it is unset.
   */
  inline requested_t requested(std::string_view configured, const char *environment) {
    requested_t out;
    out.value = std::string {normalize(configured).value_or("auto")};
    if (environment == nullptr || *environment == '\0') {
      return out;
    }
    if (const auto value = normalize(environment)) {
      out.value = std::string {*value};
      out.from_environment = true;
    } else {
      out.ignored_environment = environment;
    }
    return out;
  }

  /** What was observed about the host. Only read for `auto`. */
  struct facts_t {
    /// The driver is loaded, its interface is new enough and it has every
    /// capability Hermes requires, and a render node of it can be opened.
    bool hermes_kms_ready {false};
    /// Why Hermes-KMS is not ready, for the log; empty when it is.
    std::string hermes_kms_problem;
    /// libevdi is installed and the evdi module is loaded.
    bool evdi_ready {false};
    /// Why EVDI is not ready, for the log; empty when it is.
    std::string evdi_problem;
  };

  struct selection_t {
    backend_e backend {backend_e::none};
    /// The backend was chosen by `auto`, not named.
    bool automatic {false};
    /// One sentence on why, written for the log and the readiness report.
    std::string reason;
  };

  /**
   * @brief Pick the backend for @p requested.
   *
   * An explicit value keeps the meaning it always had: `hermes_kms` stays
   * Hermes-KMS even when the driver is missing - the user asked for it, and
   * the readiness report says what is wrong - and `evdi` stays EVDI. Only
   * `auto` looks at @p facts: Hermes-KMS when it is ready, else EVDI when it
   * is ready, else none.
   */
  inline selection_t select(std::string_view requested, const facts_t &facts) {
    const auto value = normalize(requested).value_or("auto");
    if (value == "hermes_kms") {
      return {backend_e::hermes_kms, false, "virtual_display_backend is set to hermes_kms."};
    }
    if (value == "evdi") {
      return {backend_e::evdi, false, "virtual_display_backend is set to evdi."};
    }
    if (value == "none") {
      return {backend_e::none, false, "virtual_display_backend is set to none."};
    }

    if (facts.hermes_kms_ready) {
      return {backend_e::hermes_kms, true, "Hermes-KMS is loaded and ready."};
    }
    const std::string kms_problem =
      facts.hermes_kms_problem.empty() ? "Hermes-KMS is not ready" : facts.hermes_kms_problem;
    if (facts.evdi_ready) {
      return {backend_e::evdi, true, kms_problem + "; EVDI is ready."};
    }
    const std::string evdi_problem = facts.evdi_problem.empty() ? "EVDI is not ready" : facts.evdi_problem;
    return {
      backend_e::none,
      true,
      kms_problem + "; " + evdi_problem + ". Virtual displays are unavailable until one of them is installed.",
    };
  }

  /**
   * @brief Whether a session whose Hermes-KMS output never came up may retry on EVDI.
   *
   * Only when `auto` picked Hermes-KMS: someone who named hermes_kms asked not
   * to be moved, and a host without EVDI has nothing to move to.
   */
  inline bool session_may_fall_back_to_evdi(const selection_t &selection, bool evdi_ready) {
    return selection.automatic && selection.backend == backend_e::hermes_kms && evdi_ready;
  }

}  // namespace VDISPLAY::backend_selection
