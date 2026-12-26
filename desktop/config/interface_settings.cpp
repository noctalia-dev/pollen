#include "config/interface_settings.h"

#include "config/config_service.h"
#include "icons/icon_theme_config.h"
#include "pollen-desktop-ipc/fonts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <memory>
#include <pango/pangocairo.h>

namespace pollen::desktop::config {
  namespace fs = std::filesystem;
  namespace {
    std::vector<fs::path> gtkSettingsFiles() {
      const fs::path home = g_get_user_config_dir();
      return {home / "gtk-3.0/settings.ini", home / "gtk-4.0/settings.ini"};
    }

    template <class Parse> std::string gtkPreference(const char* key, Parse parse) {
      for (const auto& path : gtkSettingsFiles()) {
        g_autoptr(GKeyFile) file = g_key_file_new();
        if (g_key_file_load_from_file(file, path.c_str(), G_KEY_FILE_NONE, nullptr)) {
          g_autofree char* value = g_key_file_get_string(file, "Settings", key, nullptr);
          if (value) {
            if (auto name = parse(StringUtils::unquote(StringUtils::trim(value))); !name.empty()) {
              return name;
            }
          }
        }
      }
      return {};
    }

    std::string family(const std::string& value) {
      g_autoptr(PangoFontDescription) desc = pango_font_description_from_string(value.c_str());
      const char* name = desc ? pango_font_description_get_family(desc) : nullptr;
      return name ? StringUtils::trim(name) : std::string{};
    }

    std::string accountFont(const ConfigService& config, InterfacePreference pref) {
      g_autoptr(GSettings) settings = interfaceSettings(pref.key);
      g_autoptr(GVariant) value = settings ? g_settings_get_user_value(settings, pref.key) : nullptr;
      if (!value) {
        return {};
      }
      const char* current = g_variant_get_string(value, nullptr);
      // Never inherit our own published family. Reset and size-only changes use the previous choice (ipc_config_test).
      const auto saved = config.stateStringArray(pref.owner, kBackup);
      if (saved && !saved->empty() && saved->front() == current) {
        return saved->size() == 2 ? family(saved->back()) : std::string{};
      }
      return family(current);
    }

    std::string matchedFamily(const char* alias) {
      g_autoptr(PangoContext) context = pango_font_map_create_context(pango_cairo_font_map_get_default());
      g_autoptr(PangoFontDescription) desc = pango_font_description_new();
      pango_font_description_set_family(desc, alias);
      pango_font_description_set_absolute_size(desc, ipc::fonts::defaultSize * PANGO_SCALE);
      g_autoptr(PangoFont) font = pango_context_load_font(context, desc);
      g_autoptr(PangoFontDescription) actual = font ? pango_font_describe(font) : nullptr;
      const char* name = actual ? pango_font_description_get_family(actual) : nullptr;
      return name ? name : alias;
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
    // Desktop has its own event loop. Let GSettings process pending file
    // changes before reading or writing, without dispatching unrelated GLib work.
    static const std::unique_ptr<GMainContext, decltype(&g_main_context_unref)> context(
        g_main_context_new(), g_main_context_unref
    );
    g_autoptr(GMainContextPusher) scope = g_main_context_pusher_new(context.get());
    while (g_main_context_iteration(context.get(), false)) {
    }
    return g_settings_new_full(schema, nullptr, nullptr);
  }

  std::vector<fs::path> interfacePreferenceFiles() {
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

  std::string systemGtkTheme() {
    if (g_autoptr(GSettings) settings = interfaceSettings("gtk-theme")) {
      g_autofree char* current = g_settings_get_string(settings, "gtk-theme");
      return current;
    }
    return gtkPreference("gtk-theme-name", [](const std::string& value) { return value; });
  }

  std::string systemIconTheme() {
    const auto installed = [](const std::string& name) { return iconThemeInstalled(name) ? name : std::string{}; };
    constexpr char iconKey[] = "icon-theme";
    if (g_autoptr(GSettings) settings = interfaceSettings(iconKey)) {
      g_autofree char* value = g_settings_get_string(settings, iconKey);
      if (auto name = installed(StringUtils::unquote(StringUtils::trim(value))); !name.empty()) {
        return name;
      }
    }
    return gtkPreference("gtk-icon-theme-name", installed);
  }

  std::string fontName(const std::string& family, int pixels) {
    g_autoptr(PangoFontDescription) desc = pango_font_description_new();
    pango_font_description_set_family(desc, family.c_str());
    pango_font_description_set_size(desc, static_cast<int>(ipc::fonts::points(pixels) * PANGO_SCALE));
    g_autofree char* name = pango_font_description_to_string(desc);
    return name;
  }

  text::FontFamilies systemFonts(const ConfigService& config) {
    auto regular = accountFont(config, kInterfaceFont);
    if (regular.empty()) {
      regular = gtkPreference("gtk-font-name", family);
    }
    auto mono = accountFont(config, kMonospaceFont);
    return {regular.empty() ? matchedFamily("sans-serif") : regular, mono.empty() ? matchedFamily("monospace") : mono};
  }
} // namespace pollen::desktop::config
