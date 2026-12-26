#pragma once

#include "system/process/process.h"

#include <atomic>
#include <gio/gio.h>
#include <memory>
#include <string>
#include <string_view>

namespace pollen::desktop::theme {
  // Direct launches and GIO callbacks share these defaults. The Desktop environment stays unchanged.
  enum class QtThemeSource { Default, Account, Session };
  inline std::atomic<QtThemeSource> qtThemeSource{QtThemeSource::Default};
  inline std::atomic<std::shared_ptr<const std::string>> qtWidgetStyle;
  inline constexpr char kQtStyleOverride[] = "QT_STYLE_OVERRIDE";
  inline constexpr char kQtPlatformTheme[] = "QT_QPA_PLATFORMTHEME";
  inline constexpr char kKdeSessionVersion[] = "KDE_SESSION_VERSION";
  inline constexpr char kConfigDirs[] = "XDG_CONFIG_DIRS";

  inline std::string qtSessionDirectory() { return std::string(g_get_user_runtime_dir()) + "/pollen-qt"; }

  inline const char* qtStyleOverride() {
    const char* style = g_getenv(kQtStyleOverride);
    return style ? style : "";
  }

  inline bool qtPlatformOverridden(const char* platform = g_getenv(kQtPlatformTheme)) {
    return platform && *platform && std::string_view(platform) != "kde";
  }

  inline std::vector<process::EnvOverride> qtLaunchEnvironment() {
    std::vector<process::EnvOverride> env;
    if (const auto style = qtWidgetStyle.load(); style && !*qtStyleOverride()) {
      env.push_back({kQtStyleOverride, *style});
    }
    // Emit only defaults we own so the session leaves explicit values alone on logout.
    const char* platform = g_getenv(kQtPlatformTheme);
    const auto source = qtThemeSource.load();
    if (source != QtThemeSource::Default && !qtPlatformOverridden(platform)) {
      if (!platform || !*platform) {
        env.push_back({kQtPlatformTheme, "kde"});
      }
      // The built-in Qt KDE theme checks the version before reading kdeglobals.
      if (const char* version = g_getenv(kKdeSessionVersion); !version || !*version) {
        env.push_back({kKdeSessionVersion, "6"});
      }
      if (source == QtThemeSource::Session) {
        const char* configured = g_getenv(kConfigDirs);
        const std::string_view dirs = configured && *configured ? configured : "/etc/xdg";
        const auto prefix = qtSessionDirectory() + ":";
        if (!dirs.starts_with(prefix) && dirs.find_first_of("\r\n") == std::string_view::npos) {
          env.push_back({kConfigDirs, prefix + std::string(dirs)});
        }
      }
    }
    return env;
  }

  inline void applyQtEnvironment(GAppLaunchContext* context) {
    for (const auto& item : qtLaunchEnvironment()) {
      g_app_launch_context_setenv(context, item.name.c_str(), item.value->c_str());
    }
  }
} // namespace pollen::desktop::theme
