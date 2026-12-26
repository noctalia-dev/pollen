#include "system/xdg_autostart.h"

#include <gio/gdesktopappinfo.h>
#include <print>
#include <string>
#include <unordered_set>

namespace pollen::desktop {

  void launchXdgAutostart() {
    std::unordered_set<std::string> seen;
    const auto scan = [&seen](const char* root) {
      if (!g_path_is_absolute(root)) {
        return;
      }
      g_autofree char* path = g_build_filename(root, "autostart", nullptr);
      g_autoptr(GDir) dir = g_dir_open(path, 0, nullptr);
      if (!dir) {
        return;
      }
      while (const char* name = g_dir_read_name(dir)) {
        // Even a disabled override or a failed TryExec masks lower-priority files.
        if (!g_str_has_suffix(name, ".desktop") || !seen.emplace(name).second) {
          continue;
        }
        g_autofree char* file = g_build_filename(path, name, nullptr);
        if (!g_file_test(file, G_FILE_TEST_IS_REGULAR)) {
          continue;
        }
        // GIO checks TryExec at load time. NoDisplay only hides an app from menus.
        g_autoptr(GDesktopAppInfo) app = g_desktop_app_info_new_from_filename(file);
        if (!app || g_desktop_app_info_get_is_hidden(app) || !g_desktop_app_info_get_show_in(app, nullptr)) {
          continue;
        }
        g_autoptr(GError) error = nullptr;
        if (!g_app_info_launch(G_APP_INFO(app), nullptr, nullptr, &error)) {
          std::println(stderr, "pollen-session: Could not start {}: {}", file, error->message);
        }
      }
    };
    scan(g_get_user_config_dir());
    for (const auto* dir = g_get_system_config_dirs(); *dir; ++dir) {
      scan(*dir);
    }
  }
} // namespace pollen::desktop
