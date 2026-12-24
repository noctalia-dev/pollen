#pragma once

#include "system/process/process.h"

#include <filesystem>
#include <gio/gio.h>
#include <string_view>

namespace pollen::desktop::theme {
  inline std::filesystem::path qtDefaultsPath() {
    const char* runtime = g_getenv("XDG_RUNTIME_DIR");
    if (!runtime || !g_path_is_absolute(runtime)) {
      return {};
    }
    return std::filesystem::path(runtime) / "pollen" / "qt" / "kdeglobals";
  }

  inline bool qtPlatformOverridden() {
    const char* platform = g_getenv("QT_QPA_PLATFORMTHEME");
    return platform && *platform && std::string_view(platform) != "kde";
  }

  inline std::vector<process::EnvOverride> qtLaunchEnvironment() {
    const auto path = qtDefaultsPath();
    if (qtPlatformOverridden() || path.empty() || !g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR)) {
      return {};
    }
    const char* dirs = g_getenv("XDG_CONFIG_DIRS");
    std::vector<process::EnvOverride> env{
        {"XDG_CONFIG_DIRS", path.parent_path().string() + ":" + (dirs && *dirs ? dirs : "/etc/xdg")},
        {"QT_QPA_PLATFORMTHEME", "kde"},
    };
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
