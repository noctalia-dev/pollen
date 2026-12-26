#include "theme/qt_color_scheme.h"

#include "config/atomic_file.h"
#include "config/config_service.h"
#include "config/interface_settings.h"
#include "core/log.h"
#include "icons/freedesktop_key_file.h"
#include "theme/kde_color_notify.h"
#include "theme/qt_environment.h"
#include "theme/qt_widget_style.h"
#include "theme/theme_service.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <filesystem>
#include <glib.h>
#include <nlohmann/json.hpp>
#include <optional>
#include <ranges>
#include <unistd.h>
#include <utility>
#include <vector>

namespace pollen::desktop::theme {
  namespace {
    namespace fs = std::filesystem;
    constexpr Logger kLog("qt-color-scheme");

    std::vector<fs::path> schemeDirs() {
      std::vector<fs::path> dirs{fs::path(g_get_user_data_dir()) / "color-schemes"};
      for (const auto* dir = g_get_system_data_dirs(); *dir; ++dir) {
        dirs.push_back(fs::path(*dir) / "color-schemes");
      }
      return dirs;
    }

    bool validId(const std::string& id) {
      return !id.empty()
          && id.find_first_of("/\\\r\n") == std::string::npos
          && g_utf8_validate(id.data(), static_cast<gssize>(id.size()), nullptr);
    }

    std::optional<std::string> configuredScheme(const fs::path& dir) {
      const auto path = dir / "kdeglobals";
      if (!g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR)) {
        return {};
      }
      if (auto parsed = freedesktop::parseKeyFile(path)) {
        for (const auto* group : {"General", "UiSettings"}) {
          if (auto id = parsed->file.value(group, "ColorScheme")) {
            return freedesktop::unescapeValue(*id);
          }
        }
      }
      return {};
    }

    std::string inheritedScheme() {
      auto id = configuredScheme(g_get_user_config_dir());
      for (const auto* dir = g_get_system_config_dirs(); !id && *dir; ++dir) {
        id = configuredScheme(*dir);
      }
      return id && validId(*id) ? *id : std::string{};
    }

    std::optional<freedesktop::KeyFile> readScheme(const fs::path& path) {
      if (!g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR)) {
        return {};
      }
      auto parsed = freedesktop::parseKeyFile(path);
      if (!parsed
          || (!parsed->file.value("Colors:Window", "BackgroundNormal")
              && !parsed->file.value("Colors:View", "BackgroundNormal"))) {
        return {};
      }
      return std::move(parsed->file);
    }

    std::string label(const freedesktop::KeyFile& scheme, const std::string& id) {
      for (const auto* locale = g_get_language_names(); *locale; ++locale) {
        auto name = scheme.value("General", std::string("Name[") + *locale + "]");
        if (name && !name->empty()) {
          return freedesktop::unescapeValue(*name);
        }
      }
      auto name = scheme.value("General", "Name");
      return name && !name->empty() ? freedesktop::unescapeValue(*name) : id;
    }

    using Values = KdeConfig::Values;

    void recordChanges(KdeChanges& changed, const Values& before, const Values& after) {
      const auto differs = [&](auto include) {
        return !std::ranges::equal(before | std::views::filter(include), after | std::views::filter(include));
      };
      changed.icons |= differs([](const auto& entry) { return entry.first == "Icons"; });
      changed.colors |= differs([](const auto& entry) { return entry.first != "Icons"; });
    }

    bool hasPlasmaTheme() {
      const auto installed = [](const fs::path& plugins) {
        return plugins.is_absolute()
            && g_file_test((plugins / "platformthemes/KDEPlasmaPlatformTheme6.so").c_str(), G_FILE_TEST_IS_REGULAR);
      };
      if (const char* paths = g_getenv("QT_PLUGIN_PATH")) {
        for (const auto path : StringUtils::split(paths, G_SEARCHPATH_SEPARATOR)) {
          if (installed(path)) {
            return true;
          }
        }
      }
      // Check the Qt plugin directories under system prefixes without loading
      // plugins. Meson's libdir also covers multiarch layouts.
      for (const auto* dir = g_get_system_data_dirs(); *dir; ++dir) {
        fs::path data(*dir);
        if (!data.has_filename()) {
          data = data.parent_path();
        }
        if (data.filename() != "share") {
          continue;
        }
        const auto prefix = data.parent_path();
        if (installed(prefix / POLLEN_LIBDIR / "qt6/plugins") || installed(prefix / "lib/qt-6/plugins")) {
          return true;
        }
        for (const std::string_view lib : {"lib", "lib64"}) {
          if (lib != POLLEN_LIBDIR && installed(prefix / lib / "qt6/plugins")) {
            return true;
          }
        }
      }
      return false;
    }

    bool colorEntry(std::string_view group, std::string_view key) {
      if (group == "General" || group == "UiSettings") {
        return key == "ColorScheme";
      }
      if (group == "KDE") {
        return key == "contrast";
      }
      if (group == "WM") {
        return key == "activeBackground"
            || key == "activeBlend"
            || key == "activeForeground"
            || key == "inactiveBackground"
            || key == "inactiveBlend"
            || key == "inactiveForeground";
      }
      if (group.starts_with("Colors:")) {
        return key.starts_with("Background") || key.starts_with("Foreground") || key.starts_with("Decoration");
      }
      return (group == "ColorEffects:Disabled" || group == "ColorEffects:Inactive")
          && (key == "Enable"
              || key == "ChangeSelectionColor"
              || key == "Color"
              || key == "ColorEffect"
              || key == "ColorAmount"
              || key == "IntensityEffect"
              || key == "IntensityAmount"
              || key == "ContrastEffect"
              || key == "ContrastAmount");
    }

    Values palette(const std::string& id) {
      if (validId(id)) {
        for (const auto& dir : schemeDirs()) {
          if (auto scheme = readScheme(dir / (id + ".colors"))) {
            Values result;
            for (const auto& group : scheme->sectionNames()) {
              for (const auto& [key, value] : *scheme->section(group)) {
                if (group != "UiSettings" && colorEntry(group, key) && !key.contains("[$")) {
                  result[group][key] = value;
                }
              }
            }
            // The file stem identifies the installed scheme, even if its metadata disagrees.
            result["General"]["ColorScheme"] = id;
            return result;
          }
        }
      }
      return {};
    }

    struct Selection {
      bool existed = false;
      Values before;
      Values applied;

      Selection takeIcons() {
        Selection icons;
        icons.before.insert(before.extract("Icons"));
        icons.applied.insert(applied.extract("Icons"));
        return icons;
      }
    };

    bool validSettings(const Values& entries) {
      for (const auto& [group, keys] : entries) {
        for (const auto& [key, value] : keys) {
          if (!(colorEntry(group, key) || (group == "Icons" && key == "Theme"))
              || group.find_first_of("\r\n") != std::string::npos
              || key.find_first_of("\r\n=") != std::string::npos
              || value.find_first_of("\r\n") != std::string::npos) {
            return false;
          }
        }
      }
      return true;
    }

    bool syncSession(const Values& values, KdeChanges& changed) {
      const auto dir = qtSessionDirectory();
      const auto path = fs::path(dir) / "kdeglobals";
      std::error_code ec;
      // Never publish, replace or remove an account file through a linked directory.
      const auto parent = fs::symlink_status(dir, ec);
      if (!path.is_absolute()
          || dir.find_first_of(":\r\n") != std::string::npos
          || (parent.type() != fs::file_type::not_found && !fs::is_directory(parent))) {
        return values.empty();
      }
      const auto status = fs::symlink_status(path, ec);
      if (status.type() == fs::file_type::not_found && values.empty()) {
        return true;
      }
      if (status.type() != fs::file_type::not_found && !fs::is_regular_file(status)) {
        return false;
      }
      const auto previous = KdeConfig::read(path, false);
      if (values.empty()) {
        if (!fs::remove(path, ec)) {
          return false;
        }
        if (previous) {
          recordChanges(changed, previous->values, {});
        }
        return true;
      }
      if (!validSettings(values)) {
        return false;
      }

      // KConfig reads account settings last. Mark only our selected keys immutable
      // in this session's search path (test_session_qt_isolation).
      Values scoped;
      for (const auto& [group, entries] : values) {
        for (const auto& [key, value] : entries) {
          scoped[group][key + "[$i]"] = value;
        }
      }
      if (previous && previous->values == scoped) {
        return true;
      }
      const auto text = KdeConfig{}.serialize(scoped);
      if (g_mkdir_with_parents(dir.c_str(), 0700) != 0
          || !g_file_set_contents_full(path.c_str(), text.c_str(), -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, nullptr)) {
        return false;
      }
      const Values empty;
      recordChanges(changed, previous ? previous->values : empty, scoped);
      return true;
    }

    std::optional<Selection> decode(const std::string& text) {
      try {
        const auto data = nlohmann::json::parse(text);
        Selection saved{
            data.at("existed").get<bool>(), data.at("before").get<Values>(), data.at("applied").get<Values>()
        };
        const bool colors = saved.applied.contains("General") && saved.applied.at("General").contains("ColorScheme");
        const bool iconsOnly =
            saved.applied.size() == 1 && saved.applied.contains("Icons") && saved.applied.at("Icons").contains("Theme");
        if ((colors || iconsOnly) && validSettings(saved.applied) && validSettings(saved.before)) {
          return saved;
        }
      } catch (const nlohmann::json::exception& e) {
        kLog.warn("Could not read the previous Qt appearance: {}", e.what());
      }
      return {};
    }

    // Restore only entries still owned by Pollen. An absent key and an empty value
    // have different meanings in kdeglobals (template_refresh_test).
    bool restore(Values& values, const Selection& saved) {
      bool changedExternally = false;
      for (const auto& [name, keys] : saved.applied) {
        auto group = values.find(name);
        if (group == values.end()) {
          changedExternally = true;
          continue;
        }
        const auto prior = saved.before.find(name);
        for (const auto& [key, applied] : keys) {
          auto entry = group->second.find(key);
          if (entry == group->second.end() || entry->second != applied) {
            changedExternally = true;
          } else if (prior != saved.before.end() && prior->second.contains(key)) {
            entry->second = prior->second.at(key);
          } else {
            group->second.erase(entry);
          }
        }
        if (group->second.empty() && prior == saved.before.end()) {
          values.erase(group);
        }
      }
      return changedExternally;
    }

    bool overlay(Values& values, Selection& next) {
      for (const auto& [name, keys] : next.applied) {
        if (values.contains("$i") || values.contains(name + "][$i")) {
          return false;
        }
        if (auto group = values.find(name); group != values.end()) {
          auto& before = next.before[name];
          for (const auto& key : std::views::keys(keys)) {
            if (group->second.contains(key + "[$i]")) {
              return false;
            }
            if (auto it = group->second.find(key); it != group->second.end()) {
              before.emplace(*it);
            }
          }
        }
        auto& target = values[name];
        for (const auto& [key, value] : keys) {
          target.insert_or_assign(key, value);
        }
      }
      return true;
    }

    constexpr std::string_view kOwner = ipc::qt::key;
    constexpr std::string_view kBackup = "selection";

    bool writable(const fs::path& path, const fs::file_status& status) {
      if (status.type() == fs::file_type::not_found) {
        return true;
      }
      constexpr auto writeBits = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
      return fs::is_regular_file(status)
          && (status.permissions() & writeBits) != fs::perms::none
          && ::access(path.c_str(), W_OK) == 0;
    }
  } // namespace

  void QtColorScheme::prepareLogin() const {
    const auto& theme = m_config.config().theme;
    constexpr auto qt = "qt";
    if (theme.qtColorScheme != ipc::qt::generatedId
        || !theme.templates.enableBuiltinTemplates
        || !std::ranges::contains(theme.templates.builtinIds, qt)) {
      return;
    }

    // Login publishes the environment before Desktop's first template pass (test_session_qt_template).
    const auto file = schemeDirs().front() / (theme.qtColorScheme + ".colors");
    std::error_code ec;
    if (fs::symlink_status(file, ec).type() == fs::file_type::not_found) {
      ThemeService::renderLoginTemplate(m_config, qt);
    }
  }

  QtColorScheme::Result QtColorScheme::syncAccount(const std::string& id, Values values, KdeChanges& changed) {
    if (!m_config.stateParseError().empty() || !m_config.stateOwnerValid(kOwner)) {
      return Result::Failed;
    }
    const auto previous = m_config.stateString(kOwner, kBackup);
    if (!previous && m_config.stateContains(kOwner, kBackup)) {
      return Result::Failed;
    }
    if (!previous && values.empty()) {
      return Result::Ready;
    }

    const auto path = fs::path(g_get_user_config_dir()) / "kdeglobals";
    const auto target = resolveAtomicWriteTarget(path);
    if (!target) {
      return Result::Failed;
    }
    std::error_code ec;
    const auto status = fs::status(target->path, ec);
    const bool exists = fs::exists(status);
    if ((!exists && target->throughSymlink) || !writable(target->path, status)) {
      return Result::Failed;
    }
    auto document = KdeConfig::read(target->path, false);
    if (!document) {
      kLog.warn("{}", document.error());
      return Result::Failed;
    }
    auto updated = document->values;
    Selection saved{.existed = exists};
    if (previous) {
      auto decoded = decode(*previous);
      if (!decoded) {
        return Result::Failed;
      }
      saved = std::move(*decoded);
    }

    // Keep ownership independent. A later icon edit must survive palette
    // refreshes, and a paused palette must still allow an icon reset.
    Selection next{.existed = saved.existed, .applied = std::move(values)};
    auto oldIcons = saved.takeIcons();
    auto newIcons = next.takeIcons();
    const auto reconcile = [&](Selection& old, Selection& desired, bool sameChoice) {
      if (old.applied.empty() && desired.applied.empty()) {
        return Result::Ready;
      }
      auto candidate = updated;
      if (restore(candidate, old) && sameChoice) {
        desired = std::move(old);
        return Result::ChangedExternally;
      }
      if (!overlay(candidate, desired)) {
        desired = std::move(old);
        return Result::Failed;
      }
      updated = std::move(candidate);
      return Result::Ready;
    };
    const bool sameScheme = !id.empty()
        && (!m_choice || *m_choice == id)
        && saved.applied.contains("General")
        && saved.applied.at("General").at("ColorScheme") == id;
    const auto colors = reconcile(saved, next, sameScheme);
    const auto icons = reconcile(oldIcons, newIcons, oldIcons.applied == newIcons.applied);
    next.before.merge(newIcons.before);
    next.applied.merge(newIcons.applied);
    if (!validSettings(next.applied) || !validSettings(next.before)) {
      return Result::Failed;
    }
    const bool active = !next.applied.empty();
    // Persist the recovery data first. Never change the account without a usable backup.
    if (active) {
      const nlohmann::json backup{{"existed", next.existed}, {"before", next.before}, {"applied", next.applied}};
      if (!m_config.setStateString(kOwner, kBackup, backup.dump())) {
        return Result::Failed;
      }
    }
    if (updated != document->values) {
      const auto contents = document->serialize(updated);
      const auto mode = exists ? status.permissions() : FileUtils::privateFileMode();
      const bool removeFile = !next.existed && contents.empty() && !target->throughSymlink;
      const bool ok = removeFile ? fs::remove(path, ec) : writeTextFileAtomic(target->path, contents, mode);
      if (!ok) {
        if (active
            && !(previous ? m_config.setStateString(kOwner, kBackup, *previous) : m_config.clearStateOwner(kOwner))) {
          kLog.warn("Could not restore the previous Qt selection state");
        }
        return Result::Failed;
      }
      recordChanges(changed, document->values, updated);
    }
    if (!active && previous && !m_config.clearStateOwner(kOwner)) {
      return Result::Failed;
    }
    return icons == Result::Failed ? Result::Failed : colors;
  }

  ipc::qt::Catalog QtColorScheme::catalog() const {
    g_autofree char* styleOverride = g_utf8_make_valid(qtStyleOverride(), -1);
    ipc::qt::Catalog result{
        .current = inheritedScheme(),
        .overridden = qtPlatformOverridden(),
        .failed = m_result == Result::Failed,
        .changedExternally = m_result == Result::ChangedExternally,
        .widgetStyles = qtWidgetStyles(),
        .styleOverride = styleOverride
    };
    for (const auto& root : schemeDirs()) {
      g_autoptr(GDir) dir = g_dir_open(root.c_str(), 0, nullptr);
      if (!dir) {
        continue;
      }
      while (const char* entry = g_dir_read_name(dir)) {
        const fs::path path = root / entry;
        if (path.extension() != ".colors") {
          continue;
        }
        const auto id = path.stem().string();
        if (validId(id) && !result.schemes.contains(id)) {
          if (auto scheme = readScheme(path)) {
            result.schemes.emplace(id, label(*scheme, id));
          }
        }
      }
    }
    return result;
  }

  void QtColorScheme::apply(const std::string& id) {
    auto values = palette(id);
    const bool hasColors = !values.empty();
    const char* platform = g_getenv(kQtPlatformTheme);
    // An icon choice alone must never switch the app's Qt platform theme.
    const bool usesKde = platform && *platform ? !qtPlatformOverridden(platform) : hasColors;
    const auto& icons = m_config.config().shell.iconTheme;
    if (usesKde
        && m_config.hasOverride({"shell", "icon_theme"})
        && validId(icons)
        && config::iconThemeInstalled(icons)) {
      values["Icons"]["Theme"] = icons;
    }
    // Pausing account writes must not leave new apps with just a widget
    // style and no platform palette (test_session_appearance).
    auto target = values.empty() ? QtThemeSource::Default : QtThemeSource::Account;
    KdeChanges changed;
    if (!values.empty() && hasPlasmaTheme()) {
      // Release a previous account selection only after publishing the private settings.
      if (!syncSession(values, changed)) {
        m_result = Result::Failed;
      } else {
        target = QtThemeSource::Session;
        m_result = syncAccount({}, {}, changed);
      }
    } else {
      // KColorSchemeManager treats UiSettings as an app override and ignores
      // live changes. Only the startup fallback needs this key.
      if (hasColors) {
        values["UiSettings"]["ColorScheme"] = id;
      }
      m_result = syncAccount(id, std::move(values), changed);
      if (!syncSession({}, changed)) {
        m_result = Result::Failed;
      }
    }
    m_choice = id;
    qtThemeSource = target;
    if (m_result == Result::Failed) {
      kLog.warn("Could not update Qt appearance in kdeglobals");
    }
    if (changed.colors || changed.icons) {
      if (const auto error = notifyKdeAppearanceChanged(changed); !error.empty()) {
        kLog.warn("Applied Qt appearance but could not notify applications: {}", error);
      }
    }
  }

} // namespace pollen::desktop::theme
