#include "config/interface_settings.h"

#include "icons/icon_theme_config.h"
#include "util/string_utils.h"

#include <algorithm>

namespace pollen::desktop::config {
  namespace fs = std::filesystem;
  namespace {
    std::vector<fs::path> gtkSettingsFiles() {
      const fs::path home = g_get_user_config_dir();
      return {home / "gtk-3.0/settings.ini", home / "gtk-4.0/settings.ini"};
    }
  } // namespace

  GSettings* interfaceSettings(const char* name, const GVariantType* type) {
    auto* source = g_settings_schema_source_get_default();
    g_autoptr(GSettingsSchema) schema =
        source ? g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", true) : nullptr;
    if (!schema || !g_settings_schema_has_key(schema, name) || !g_settings_schema_get_path(schema)) {
      return nullptr;
    }
    g_autoptr(GSettingsSchemaKey) key = g_settings_schema_get_key(schema, name);
    if (!g_variant_type_equal(g_settings_schema_key_get_value_type(key), type)) {
      return nullptr;
    }
    return g_settings_new_full(schema, nullptr, nullptr);
  }

  std::vector<fs::path> iconPreferenceFiles() {
    auto paths = gtkSettingsFiles();
    // A write to the usual dconf database is a hint to re-read GSettings. Other backends use the periodic check.
    paths.push_back(fs::path(g_get_user_config_dir()) / "dconf/user");
    return paths;
  }

  bool iconThemeInstalled(const std::string& name) {
    if (name.empty() || name == "." || name == ".." || name.contains('/')) {
      return false;
    }
    return std::ranges::any_of(icon_theme::baseDirs(), [&](const auto& root) {
      return g_file_test((fs::path(root) / name / "index.theme").c_str(), G_FILE_TEST_IS_REGULAR) != 0;
    });
  }

  std::string systemIconTheme() {
    const auto installed = [](const char* value) -> std::string {
      if (value) {
        auto name = StringUtils::unquote(StringUtils::trim(value));
        if (iconThemeInstalled(name)) {
          return name;
        }
      }
      return {};
    };

    constexpr char iconKey[] = "icon-theme";
    if (g_autoptr(GSettings) settings = interfaceSettings(iconKey)) {
      g_autofree char* value = g_settings_get_string(settings, iconKey);
      if (auto name = installed(value); !name.empty()) {
        return name;
      }
    }
    for (const auto& path : gtkSettingsFiles()) {
      g_autoptr(GKeyFile) file = g_key_file_new();
      if (g_key_file_load_from_file(file, path.c_str(), G_KEY_FILE_NONE, nullptr)) {
        g_autofree char* value = g_key_file_get_string(file, "Settings", "gtk-icon-theme-name", nullptr);
        if (auto name = installed(value); !name.empty()) {
          return name;
        }
      }
    }
    return {};
  }
} // namespace pollen::desktop::config
