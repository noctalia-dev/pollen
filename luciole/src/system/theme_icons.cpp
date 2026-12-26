#include "system/theme_icons.h"

#include "icons/freedesktop_key_file.h"
#include "icons/icon_resolver.h"

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace luciole {
  namespace fs = std::filesystem;

  std::vector<ThemedIcon> listThemeIcons() {
    static std::mutex mutex;
    static std::optional<std::pair<std::uint64_t, std::vector<ThemedIcon>>> cached;
    const std::scoped_lock lock(mutex);
    const auto generation = IconResolver::themeGeneration();
    if (cached && cached->first == generation) {
      return cached->second;
    }

    std::unordered_set<std::string> seen;
    std::vector<ThemedIcon> names;
    const auto scan = [&](const std::string& path, std::string_view context) {
      std::error_code ec;
      for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
        auto stem = it->path().filename().string();
        if (stem.size() <= 4 || (!stem.ends_with(".svg") && !stem.ends_with(".png"))) {
          continue;
        }
        stem.resize(stem.size() - 4);
        // Avoid statting symlinks for names already found in a preferred directory.
        if (!seen.contains(stem) && it->is_regular_file(ec)) {
          seen.insert(stem);
          names.push_back({std::move(stem), std::string(context)});
        }
      }
    };

    const auto paths = IconResolver::themeWatchPaths();
    // The first index.theme describes every root of the same logical theme.
    std::string theme;
    std::optional<freedesktop::KeyFile> index;
    for (const auto& root : paths.themeRoots) {
      auto name = fs::path(root).filename().string();
      if (name != theme) {
        theme = std::move(name);
        index.reset();
        for (const auto& base : paths.baseDirs) {
          auto parsed = freedesktop::parseKeyFile(fs::path(base) / theme / "index.theme");
          if (parsed
              && !parsed->file.value("Icon Theme", "Directories").value_or("").empty()) { // check-i18n:ignore-line
            index = std::move(parsed->file);
            break;
          }
        }
      }
      const auto prefix = root + '/';
      for (const auto& dir : paths.iconDirs) {
        if (dir.starts_with(prefix)) {
          auto section = std::string_view(dir).substr(prefix.size());
          if (section.ends_with('/')) {
            section.remove_suffix(1);
          }
          scan(dir, index ? index->value(section, "Context").value_or("") : ""); // check-i18n:ignore-line
        }
      }
    }
    for (const auto& dir : paths.baseDirs) {
      scan(dir, {});
    }
    for (const auto& dir : paths.iconDirs) {
      if (dir.ends_with("/pixmaps")) {
        scan(dir, {});
      }
    }
    std::ranges::sort(names, {}, &ThemedIcon::name);
    cached.emplace(generation, names);
    return names;
  }
} // namespace luciole
