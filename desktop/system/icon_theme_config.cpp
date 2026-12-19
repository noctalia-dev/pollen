#include "system/icon_theme_config.h"

#include "core/log.h"
#include "system/freedesktop_key_file.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <gio/gio.h>
#include <memory>
#include <optional>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

  constexpr Logger kLog("icon-resolver");

  std::string trimAndUnquote(std::string_view value) { return StringUtils::unquote(StringUtils::trim(value)); }

  struct GSettingsDeleter {
    void operator()(GSettings* settings) const {
      if (settings != nullptr) {
        g_object_unref(settings);
      }
    }
  };

  GSettings* iconSettings() {
    static std::unique_ptr<GSettings, GSettingsDeleter> settings = [] {
      GSettingsSchemaSource* source = g_settings_schema_source_get_default();
      if (source == nullptr) {
        return std::unique_ptr<GSettings, GSettingsDeleter>{nullptr};
      }

      GSettingsSchema* schema = g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", TRUE);
      if (schema == nullptr) {
        return std::unique_ptr<GSettings, GSettingsDeleter>{nullptr};
      }

      const bool hasIconThemeKey = g_settings_schema_has_key(schema, "icon-theme") != FALSE;
      g_settings_schema_unref(schema);
      if (!hasIconThemeKey) {
        return std::unique_ptr<GSettings, GSettingsDeleter>{nullptr};
      }

      return std::unique_ptr<GSettings, GSettingsDeleter>{g_settings_new("org.gnome.desktop.interface")};
    }();
    return settings.get();
  }

  std::optional<std::string> readGSettingsIconTheme() {
    GSettings* settings = iconSettings();
    if (settings == nullptr) {
      return std::nullopt;
    }

    gchar* raw = g_settings_get_string(settings, "icon-theme");
    if (raw == nullptr) {
      return std::nullopt;
    }

    std::string value = trimAndUnquote(raw);
    g_free(raw);
    if (value.empty()) {
      return std::nullopt;
    }
    return value;
  }

} // namespace

namespace icon_theme {

  std::vector<std::string> splitList(std::string_view value, char separator) {
    std::vector<std::string> result;
    std::size_t start = 0;
    while (start < value.size()) {
      const std::size_t end = value.find(separator, start);
      const std::size_t len = (end == std::string_view::npos) ? (value.size() - start) : (end - start);
      std::string token(StringUtils::trim(value.substr(start, len)));
      if (!token.empty()) {
        result.push_back(std::move(token));
      }
      if (end == std::string_view::npos) {
        break;
      }
      start = end + 1;
    }
    return result;
  }

  std::vector<std::string> readGtkThemeCandidates() {
    std::vector<std::string> candidates;

    if (auto value = readGSettingsIconTheme(); value.has_value()) {
      candidates.emplace_back(std::move(*value));
    }

    const char* home = std::getenv("HOME");
    if (home != nullptr) {
      for (const char* cfg : {"/.config/gtk-3.0/settings.ini", "/.config/gtk-4.0/settings.ini"}) {
        const fs::path path = std::string(home) + cfg;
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
        if (const auto value = parsed->file.value("Settings", "gtk-icon-theme-name"); value.has_value()) {
          const std::string theme = trimAndUnquote(*value);
          if (!theme.empty()) {
            candidates.emplace_back(theme);
          }
        }
      }
    }

    return candidates;
  }

  bool themeFollowsColorScheme(const std::vector<std::string>& baseDirs, const std::string& themeName) {
    for (const auto& base : baseDirs) {
      if (const auto parsed = freedesktop::parseKeyFile(fs::path(base) / themeName / "index.theme")) {
        return parsed->file.value("Icon Theme", "FollowsColorScheme") == "true";
      }
    }
    return false;
  }

  std::pair<std::vector<IconSearchDir>, std::vector<std::string>> parseIndexTheme(const std::string& themeRoot) {
    const fs::path indexPath = fs::path(themeRoot) / "index.theme";
    const auto parsed = freedesktop::parseKeyFile(indexPath);
    if (!parsed) {
      if (parsed.error().reason != freedesktop::ParseFailure::NotFound) {
        kLog.warn("failed to parse icon theme metadata '{}': {}", indexPath.string(), parsed.error().message);
      }
      return {};
    }
    for (const auto& diagnostic : parsed->diagnostics) {
      kLog.debug(
          "ignoring malformed index.theme entry '{}:{}: {}'", indexPath.string(), diagnostic.line, diagnostic.message
      );
    }

    struct DirEntry {
      std::string path;
      int size = 0;
      int maxSize = 0;
      int minSize = 0;
      int threshold = 2;
      std::string type = "Threshold";
      bool scalable = false;
    };

    std::vector<std::string> dirNames;
    std::vector<std::string> inherits;
    std::unordered_map<std::string, DirEntry> dirMap;

    if (const auto directories = parsed->file.value("Icon Theme", "Directories"); directories.has_value()) {
      for (auto name : splitList(*directories, ',')) {
        dirNames.emplace_back(name);
        dirMap[std::move(name)].path = dirNames.back();
      }
    }
    if (const auto inherited = parsed->file.value("Icon Theme", "Inherits"); inherited.has_value()) {
      for (auto name : splitList(*inherited, ',')) {
        inherits.emplace_back(std::move(name));
      }
    }

    for (const auto& name : dirNames) {
      const auto* section = parsed->file.section(name);
      if (section == nullptr) {
        continue;
      }
      auto& entry = dirMap[name];
      if (const auto it = section->find("Size"); it != section->end()) {
        try {
          entry.size = std::stoi(it->second);
        } catch (...) {
        }
      }
      if (const auto it = section->find("Type"); it != section->end()) {
        entry.type = it->second;
        entry.scalable = (entry.type == "Scalable" || entry.type == "Threshold");
      }
      if (const auto it = section->find("MaxSize"); it != section->end()) {
        try {
          entry.maxSize = std::stoi(it->second);
        } catch (...) {
        }
      }
      entry.minSize = entry.size;
      if (const auto it = section->find("MinSize"); it != section->end()) {
        try {
          entry.minSize = std::stoi(it->second);
        } catch (...) {
        }
      }
      if (const auto it = section->find("Threshold"); it != section->end()) {
        try {
          entry.threshold = std::max(0, std::stoi(it->second));
        } catch (...) {
        }
      }
    }

    // Sort dirs: scalable first, then by size descending (MaxSize first, then use Size as a tiebreaker)
    std::ranges::stable_sort(dirNames, [&](const std::string& a, const std::string& b) {
      const auto& da = dirMap[a];
      const auto& db = dirMap[b];
      if (da.scalable != db.scalable) {
        return da.scalable > db.scalable;
      }
      if (da.maxSize != db.maxSize) {
        return da.maxSize > db.maxSize;
      }
      return da.size > db.size;
    });

    std::vector<IconSearchDir> sortedPaths;
    sortedPaths.reserve(dirNames.size());
    for (const auto& name : dirNames) {
      const auto& entry = dirMap[name];
      int minSize = entry.size;
      int maxSize = entry.size;
      if (entry.type == "Threshold") {
        minSize = std::max(1, entry.size - entry.threshold);
        maxSize = entry.size + entry.threshold;
      } else if (entry.type == "Scalable") {
        minSize = entry.minSize;
        maxSize = entry.maxSize > 0 ? entry.maxSize : entry.size;
      }
      sortedPaths.push_back(
          IconSearchDir{
              .path = name,
              .size = entry.size,
              .scalable = entry.scalable,
              .theme = {},
              .minSize = minSize,
              .maxSize = std::max(minSize, maxSize)
          }
      );
    }

    return {sortedPaths, inherits};
  }

} // namespace icon_theme
