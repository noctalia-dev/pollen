#include "system/icon_preferences.h"

#include "core/log.h"
#include "fs/gio_ptr.h"
#include "icons/freedesktop_key_file.h"
#include "icons/icon_theme_config.h"
#include "util/string_utils.h"

#include <algorithm>
#include <string_view>

namespace luciole {
  namespace fs = std::filesystem;
  namespace {
    constexpr Logger kLog("icon-preferences");

  } // namespace

  std::vector<fs::path> gtkSettingsFiles() {
    const fs::path root = g_get_user_config_dir();
    return {root / "gtk-3.0/settings.ini", root / "gtk-4.0/settings.ini"};
  }

  GSettings* createInterfaceSettings(const char* key, const GVariantType* type) {
    auto* source = g_settings_schema_source_get_default();
    g_autoptr(GSettingsSchema) schema =
        source ? g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", TRUE) : nullptr;
    if (!schema || !g_settings_schema_get_path(schema) || !g_settings_schema_has_key(schema, key)) {
      kLog.debug("desktop setting '{}' unavailable; using GTK fallback", key);
      return nullptr;
    }
    g_autoptr(GSettingsSchemaKey) setting = g_settings_schema_get_key(schema, key);
    if (!g_variant_type_equal(g_settings_schema_key_get_value_type(setting), type)) {
      return nullptr;
    }
    return g_settings_new_full(schema, nullptr, nullptr);
  }

  GSettings* createThemeSettings() { return createInterfaceSettings("icon-theme"); }

  std::vector<fs::path> iconPreferenceFiles() {
    auto files = gtkSettingsFiles();
    files.push_back(fs::path(g_get_user_config_dir()) / "dconf/user");
    return files;
  }

  std::string readIconTheme() {
    const auto bases = icon_theme::baseDirs();
    const auto installed = [&](std::string_view raw) -> std::string {
      auto name = StringUtils::unquote(StringUtils::trimView(raw));
      if (name.empty() || name == "." || name == ".." || name.contains('/')) {
        return {};
      }
      for (const auto& base : bases) {
        std::error_code ec;
        if (fs::is_directory(fs::path(base) / name, ec)) {
          return name;
        }
      }
      return {};
    };

    static const GioPtr<GSettings> settings(createThemeSettings());
    if (settings) {
      const GString value(g_settings_get_string(settings.get(), "icon-theme"));
      if (auto name = installed(value.get()); !name.empty()) {
        return name;
      }
    }
    for (const auto& path : gtkSettingsFiles()) {
      const auto parsed = freedesktop::parseKeyFile(path);
      if (!parsed) {
        if (parsed.error().reason != freedesktop::ParseFailure::NotFound) {
          kLog.warn("failed to parse GTK settings '{}': {}", path.string(), parsed.error().message);
        }
        continue;
      }
      for (const auto& diagnostic : parsed->diagnostics) {
        kLog.debug(
            "ignoring malformed GTK settings entry '{}:{}: {}'", path.string(), diagnostic.line, diagnostic.message
        );
      }
      if (const auto value = parsed->file.value("Settings", "gtk-icon-theme-name")) { // check-i18n:ignore-line
        if (auto name = installed(*value); !name.empty()) {
          return name;
        }
      }
    }
    return {};
  }
} // namespace luciole
