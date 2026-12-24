#pragma once

#include "system/process/process.h"

#include <atomic>
#include <gio/gio.h>
#include <string_view>

namespace pollen::desktop::theme {
  // Direct launches and GIO callbacks share this flag. The Desktop environment stays unchanged.
  inline std::atomic_bool qtSchemeActive{false};

  inline bool qtPlatformOverridden() {
    const char* platform = g_getenv("QT_QPA_PLATFORMTHEME");
    return platform && *platform && std::string_view(platform) != "kde";
  }

  inline std::vector<process::EnvOverride> qtLaunchEnvironment() {
    if (!qtSchemeActive || qtPlatformOverridden()) {
      return {};
    }
    std::vector<process::EnvOverride> env{{"QT_QPA_PLATFORMTHEME", "kde"}};
    // The built-in Qt KDE theme checks the version before reading kdeglobals.
    if (!g_getenv("KDE_SESSION_VERSION")) {
      env.push_back({"KDE_SESSION_VERSION", "6"});
    }
    return env;
  }

  inline void applyQtEnvironment(GAppLaunchContext* context) {
    for (const auto& item : qtLaunchEnvironment()) {
      g_app_launch_context_setenv(context, item.name.c_str(), item.value->c_str());
    }
  }
} // namespace pollen::desktop::theme
