#include "icons/icon_theme_config.h"

#include "core/files/xdg_data_dirs.h"
#include "core/log.h"
#include "icons/freedesktop_key_file.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

  constexpr Logger kLog("icon-resolver");

} // namespace

namespace icon_theme {

  std::vector<std::string> baseDirs() {
    auto roots = xdg_paths::dataDirs();
    for (auto& dir : roots) {
      dir += "/icons";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
      const auto legacy = std::string(home) + "/.icons";
      if (!std::ranges::contains(roots, legacy)) {
        roots.insert(roots.begin() + 1, legacy);
      }
    }
    return roots;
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
      for (const std::string_view raw : StringUtils::split(*directories, ',')) {
        std::string name = StringUtils::unquote(StringUtils::trim(raw));
        if (!name.empty()) {
          dirNames.emplace_back(name);
          dirMap[std::move(name)].path = dirNames.back();
        }
      }
    }
    if (const auto inherited = parsed->file.value("Icon Theme", "Inherits"); inherited.has_value()) {
      for (const std::string_view raw : StringUtils::split(*inherited, ',')) {
        std::string name = StringUtils::unquote(StringUtils::trim(raw));
        if (!name.empty()) {
          inherits.emplace_back(std::move(name));
        }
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
