#include "theme/gtk_theme.h"

#include "config/config_service.h"
#include "config/interface_settings.h"
#include "core/log.h"
#include "pollen-desktop-ipc/fonts.h"
#include "system/process/process.h"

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
    using Preference = config::InterfacePreference;
    using config::kBackup;

    const Preference kStyle{"gtk-theme", gtk::key};
    const Preference kIcons{"icon-theme", "icon_theme"};
    const Preference kCursor{"cursor-theme", "cursor_theme"};
    const Preference kSize{"cursor-size", "cursor_size", G_VARIANT_TYPE_INT32};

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

    std::optional<std::string> userValue(GSettings* settings, Preference pref) {
      g_autoptr(GVariant) value = g_settings_get_user_value(settings, pref.key);
      if (value) {
        if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32)) {
          return std::to_string(g_variant_get_int32(value));
        }
        return g_variant_get_string(value, nullptr);
      }
      return std::nullopt;
    }

    bool writeValue(GSettings* settings, Preference pref, const std::string& value) {
      if (g_variant_type_equal(pref.type, G_VARIANT_TYPE_INT32)) {
        int n = 0;
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), n);
        return error == std::errc() && end == value.data() + value.size() && g_settings_set_int(settings, pref.key, n);
      }
      return g_settings_set_string(settings, pref.key, value.c_str());
    }

    // Save the applied value and optional previous user value together. An absent value means reset the key.
    using Backup = std::vector<std::string>;
    std::optional<Backup> backup(const ConfigService& config, Preference pref) {
      if (!config.stateParseError().empty() || !config.stateOwnerValid(pref.owner)) {
        return std::nullopt;
      }
      if (!config.stateContains(pref.owner, kBackup)) {
        return Backup{};
      }
      auto saved = config.stateStringArray(pref.owner, kBackup);
      if (!saved || (saved->size() != 1 && saved->size() != 2)) {
        return std::nullopt;
      }
      return saved;
    }

    bool sync(ConfigService& config, Preference pref, const std::string& choice, bool startup = false) {
      const auto saved = backup(config, pref);
      if (!saved) {
        return false;
      }
      if (choice.empty() && saved->empty()) {
        return true;
      }
      g_autoptr(GSettings) settings = config::interfaceSettings(pref.key, pref.type);
      if (!settings || !g_settings_is_writable(settings, pref.key)) {
        return false;
      }
      const auto current = userValue(settings, pref);
      const bool owns = !saved->empty() && current == saved->front();
      if (choice.empty()) {
        if (owns) {
          if (saved->size() == 2) {
            if (!writeValue(settings, pref, saved->back())) {
              return false;
            }
          } else {
            g_settings_reset(settings, pref.key);
          }
        }
        return config.clearStateOwner(pref.owner);
      }
      // A different desktop took over. Only a new selection may opt back in, even after restart.
      if (!owns && !saved->empty() && (startup || choice == saved->front())) {
        return true;
      }
      Backup next{choice};
      if (owns && saved->size() == 2) {
        next.push_back(saved->back());
      } else if (!owns && current) {
        next.push_back(*current);
      }
      if (*saved != next && !config.setStateStringArray(pref.owner, kBackup, next)) {
        return false;
      }
      if (current == choice || writeValue(settings, pref, choice)) {
        return true;
      }
      if (!(saved->empty() ? config.clearStateOwner(pref.owner)
                           : config.setStateStringArray(pref.owner, kBackup, *saved))) {
        kLog.warn("Could not restore {} state after a failed write", pref.key);
      }
      return false;
    }

    // A pre-existing override alone does not grant ownership on startup (ipc_config_test).
    template <class T>
    bool changedChoice(const ConfigService& config, Preference pref, std::optional<T>& last, const T& choice) {
      if (last == choice) {
        return false;
      }
      const bool publish = last.has_value() || config.stateContains(pref.owner, kBackup);
      last = choice;
      return publish;
    }
  } // namespace

  void GtkThemeSync::applyColorScheme(std::string_view mode) const {
    // At login an automatic mode still needs Desktop's location and schedule.
    if (!m_config.config().theme.syncColorScheme || (mode != "light" && mode != "dark")) {
      return;
    }
    constexpr auto key = "color-scheme";
    const char* preference = mode == "light" ? "prefer-light" : "prefer-dark";
    if (g_autoptr(GSettings) settings = config::interfaceSettings(key)) {
      g_autofree char* current = g_settings_get_string(settings, key);
      if (g_strcmp0(current, preference) != 0
          && g_settings_is_writable(settings, key)
          && !g_settings_set_string(settings, key, preference)) {
        kLog.warn("Could not synchronize the app color scheme");
      }
    } else if (process::commandExists("dconf")) {
      // Some sessions have dconf but no desktop interface schema.
      const auto value = std::string("'") + preference + "'";
      (void)process::runAsync({"dconf", "write", "/org/gnome/desktop/interface/color-scheme", value.c_str()});
    }
  }

  void GtkThemeSync::apply() {
    const auto& choice = m_config.config().theme.gtkTheme;
    if (m_choice != choice) {
      m_choice = choice;
      m_failed = (choice.empty() || installed().themes.contains(choice)) && !sync(m_config, kStyle, choice);
      if (m_failed) {
        kLog.warn("Could not synchronize the GTK theme");
      }
    }

    const auto& fonts = m_config.config().shell.font;
    const bool sharedSize = m_config.hasOverride({"shell", "font", ipc::fonts::size});
    const auto resolved = m_config.fontFamilies();
    const auto shareFont = [&](Preference pref, std::optional<FontChoice>& last, const char* key,
                               const std::string& configured, const std::string& family) {
      const bool selected = sharedSize || (!configured.empty() && m_config.hasOverride({"shell", "font", key}));
      const bool startup = !last;
      // Changing an inherited family in another desktop is not a request to publish it at Pollen's size.
      const auto selection = selected ? FontChoice{configured, fonts.size} : FontChoice{};
      if (changedChoice(m_config, pref, last, selection)
          && !sync(m_config, pref, selected ? config::fontName(family, fonts.size) : std::string{}, startup)) {
        kLog.warn("Could not synchronize {}", pref.key);
      }
    };
    shareFont(config::kInterfaceFont, m_interfaceFont, ipc::fonts::family, fonts.family, resolved.regular);
    shareFont(config::kMonospaceFont, m_monospaceFont, ipc::fonts::monospace, fonts.monospace, resolved.monospace);

    // Never feed an inherited icon theme back to GSettings.
    const std::string icons = m_config.hasOverride({"shell", "icon_theme"}) ? m_config.config().shell.iconTheme : "";
    if (!changedChoice(m_config, kIcons, m_icons, icons) || (!icons.empty() && !config::iconThemeInstalled(icons))) {
      return;
    }
    if (!sync(m_config, kIcons, icons)) {
      kLog.warn("Could not synchronize the icon theme");
    }
    m_config.refreshInterfaceSettings();
  }

  bool GtkThemeSync::applyPointer(const nlohmann::json& overrides, ipc::gtk::PointerChanges changes) const {
    // The base and runtime layers belong to Umbriel. Removing a persisted choice releases that key (ipc_config_test).
    using Json = nlohmann::json;
    const Json::json_pointer themePath("/input/cursor/theme"), sizePath("/input/cursor/size");
    std::string theme, size;
    if (changes.theme && overrides.contains(themePath)) {
      const auto& name = overrides.at(themePath);
      if (!name.is_string()) {
        return false;
      }
      theme = name.get<std::string>();
    }
    if (changes.size && overrides.contains(sizePath)) {
      const auto& px = overrides.at(sizePath);
      if (!px.is_number_integer() || px < 1 || px > 512) {
        return false;
      }
      size = std::to_string(px.get<int>());
    }
    const bool themeSynced = !changes.theme || sync(m_config, kCursor, theme);
    return (!changes.size || sync(m_config, kSize, size)) && themeSynced;
  }

  ipc::gtk::Catalog GtkThemeSync::catalog() const {
    auto result = installed();
    const auto saved = backup(m_config, kStyle);
    g_autoptr(GSettings) settings = config::interfaceSettings(kStyle.key);
    result.current = config::systemGtkTheme();
    if (settings) {
      result.writable = g_settings_is_writable(settings, kStyle.key);
    }
    result.failed = m_failed || !saved;
    result.changedExternally = settings && saved && !saved->empty() && saved->front() != userValue(settings, kStyle);
    return result;
  }
} // namespace pollen::desktop::theme
