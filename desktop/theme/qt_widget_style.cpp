#include "theme/qt_widget_style.h"

#include "core/files/xdg_data_dirs.h"
#include "theme/qt_environment.h"
#include "util/string_utils.h"

#include <algorithm>
#include <filesystem>
#include <glib.h>
#include <memory>
#include <ranges>
#include <string>

namespace pollen::desktop::theme {
  namespace {
    namespace fs = std::filesystem;

    auto findStyle(const ipc::qt::Choices& styles, std::string_view id) {
      return std::ranges::find_if(styles, [id](const auto& entry) {
        return StringUtils::equalsInsensitive(entry.first, id);
      });
    }

    void readStyle(ipc::qt::Choices& styles, const fs::path& path) {
      g_autoptr(GKeyFile) file = g_key_file_new();
      if (!g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR)
          || !g_key_file_load_from_file(file, path.c_str(), G_KEY_FILE_NONE, nullptr)
          || g_key_file_get_boolean(file, "Misc", "Hidden", nullptr)) {
        return;
      }
      g_autofree char* key = g_key_file_get_string(file, "KDE", "WidgetStyle", nullptr);
      if (!key
          || !*g_strstrip(key)
          || std::string_view(key).find_first_of("/\\\r\n") != std::string_view::npos
          || findStyle(styles, key) != styles.end()) {
        return;
      }
      g_autofree char* name = g_key_file_get_locale_string(file, "Misc", "Name", nullptr, nullptr);
      styles.emplace(key, name && *name ? name : key);
    }
  } // namespace

  ipc::qt::Choices qtWidgetStyles() {
    // Fusion is built into Qt. Discover other styles without loading third-party plugins.
    ipc::qt::Choices styles{{"Fusion", "Fusion"}};
    for (const auto& dir : xdg_paths::dataDirs()) {
      const auto root = fs::path(dir) / "kstyle/themes";
      g_autoptr(GDir) entries = g_dir_open(root.c_str(), 0, nullptr);
      if (!entries) {
        continue;
      }
      while (const char* name = g_dir_read_name(entries)) {
        if (std::string_view(name).ends_with(".themerc")) {
          readStyle(styles, root / name);
        }
      }
    }
    return styles;
  }

  void applyQtWidgetStyle(std::string_view selected) {
    if (!selected.empty()) {
      const auto styles = qtWidgetStyles();
      if (const auto found = findStyle(styles, selected); found != styles.end()) {
        qtWidgetStyle.store(std::make_shared<const std::string>(found->first));
        return;
      }
    }
    qtWidgetStyle.store(nullptr);
  }
} // namespace pollen::desktop::theme
