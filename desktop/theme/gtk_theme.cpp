#include "theme/gtk_theme.h"

#include "config/config_service.h"
#include "core/log.h"

#include <charconv>
#include <filesystem>
#include <gio/gio.h>
#include <string_view>
#include <vector>

namespace pollen::desktop::theme {
  namespace {
    namespace fs = std::filesystem;
    namespace gtk = ipc::gtk;
    constexpr Logger kLog("gtk-theme");
    constexpr char kKey[] = "gtk-theme";
    constexpr char kBackup[] = "selection";

    // GTK looks for stable minor versions in descending order, then gtk-MAJOR.0.
    bool versionDirectory(std::string_view name, int major) {
      if (!name.starts_with(major == 3 ? "gtk-3." : "gtk-4.")) {
        return false;
      }
      name.remove_prefix(6);
      if (name == "0") {
        return true;
      }
      unsigned minor = 0;
      const auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), minor);
      return error == std::errc()
          && end == name.data() + name.size()
          && name.front() != '0'
          && minor % 2 == 0
          && (major == 4 || (minor >= 14 && minor <= 24));
    }

    void scan(gtk::Catalog& catalog, const fs::path& root) {
      g_autoptr(GDir) dir = g_dir_open(root.c_str(), 0, nullptr);
      if (!dir) {
        return;
      }
      while (const char* id = g_dir_read_name(dir)) {
        if (!g_utf8_validate(id, -1, nullptr)) {
          continue;
        }
        const auto theme = root / id;
        g_autoptr(GDir) subdirs = g_dir_open(theme.c_str(), 0, nullptr);
        if (!subdirs) {
          continue;
        }
        while (const char* subdir = g_dir_read_name(subdirs)) {
          const bool three = versionDirectory(subdir, 3);
          if ((three || versionDirectory(subdir, 4))
              && g_file_test((theme / subdir / "gtk.css").c_str(), G_FILE_TEST_IS_REGULAR)) {
            auto& support = catalog.themes[id];
            (three ? support.gtk3 : support.gtk4) = true;
          }
        }
      }
    }

    gtk::Catalog installed() {
      gtk::Catalog catalog;
      scan(catalog, fs::path(g_get_user_data_dir()) / "themes");
      scan(catalog, fs::path(g_get_home_dir()) / ".themes");
      for (const auto* dir = g_get_system_data_dirs(); *dir; ++dir) {
        scan(catalog, fs::path(*dir) / "themes");
      }
      if (const char* prefix = g_getenv("GTK_DATA_PREFIX"); prefix && *prefix) {
        scan(catalog, fs::path(prefix) / "share/themes");
      }
      return catalog;
    }

    GSettings* interfaceSettings() {
      auto* source = g_settings_schema_source_get_default();
      g_autoptr(GSettingsSchema) schema =
          source ? g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", true) : nullptr;
      if (!schema || !g_settings_schema_has_key(schema, kKey) || !g_settings_schema_get_path(schema)) {
        return nullptr;
      }
      g_autoptr(GSettingsSchemaKey) key = g_settings_schema_get_key(schema, kKey);
      if (!g_variant_type_equal(g_settings_schema_key_get_value_type(key), G_VARIANT_TYPE_STRING)) {
        return nullptr;
      }
      return g_settings_new_full(schema, nullptr, nullptr);
    }

    std::optional<std::string> userValue(GSettings* settings) {
      g_autoptr(GVariant) value = g_settings_get_user_value(settings, kKey);
      if (value) {
        return g_variant_get_string(value, nullptr);
      }
      return std::nullopt;
    }

    // Save the applied name and optional previous user value together. An absent value means reset the key.
    using Backup = std::vector<std::string>;
    std::optional<Backup> backup(const ConfigService& config) {
      if (!config.stateParseError().empty() || !config.stateOwnerValid(gtk::key)) {
        return std::nullopt;
      }
      if (!config.stateContains(gtk::key, kBackup)) {
        return Backup{};
      }
      auto saved = config.stateStringArray(gtk::key, kBackup);
      if (!saved || (saved->size() != 1 && saved->size() != 2)) {
        return std::nullopt;
      }
      return saved;
    }

    bool sync(ConfigService& config, const std::string& choice) {
      const auto saved = backup(config);
      if (!saved) {
        return false;
      }
      if (choice.empty() && saved->empty()) {
        return true;
      }
      g_autoptr(GSettings) settings = interfaceSettings();
      if (!settings || !g_settings_is_writable(settings, kKey)) {
        return false;
      }
      const auto current = userValue(settings);
      const bool owns = !saved->empty() && current == saved->front();
      if (choice.empty()) {
        if (owns) {
          if (saved->size() == 2) {
            if (!g_settings_set_string(settings, kKey, saved->back().c_str())) {
              return false;
            }
          } else {
            g_settings_reset(settings, kKey);
          }
        }
        return config.clearStateOwner(gtk::key);
      }
      // A different desktop took over. Only a new selection may opt back in, even after restart.
      if (!owns && !saved->empty() && choice == saved->front()) {
        return true;
      }
      if (!installed().themes.contains(choice)) {
        return true;
      }
      Backup next{choice};
      if (owns && saved->size() == 2) {
        next.push_back(saved->back());
      } else if (!owns && current) {
        next.push_back(*current);
      }
      if (*saved != next && !config.setStateStringArray(gtk::key, kBackup, next)) {
        return false;
      }
      if (current == choice || g_settings_set_string(settings, kKey, choice.c_str())) {
        return true;
      }
      if (!(saved->empty() ? config.clearStateOwner(gtk::key)
                           : config.setStateStringArray(gtk::key, kBackup, *saved))) {
        kLog.warn("Could not restore GTK theme state after a failed write");
      }
      return false;
    }
  } // namespace

  void GtkThemeSync::apply() {
    const auto& choice = m_config.config().theme.gtkTheme;
    if (m_choice == choice) {
      return;
    }
    m_choice = choice;
    m_failed = !sync(m_config, choice);
    if (m_failed) {
      kLog.warn("Could not synchronize the GTK theme");
    }
  }

  ipc::gtk::Catalog GtkThemeSync::catalog() const {
    auto result = installed();
    const auto saved = backup(m_config);
    g_autoptr(GSettings) settings = interfaceSettings();
    result.writable = settings && g_settings_is_writable(settings, kKey);
    result.failed = m_failed || !saved;
    result.changedExternally = settings && saved && !saved->empty() && saved->front() != userValue(settings);
    return result;
  }
} // namespace pollen::desktop::theme
