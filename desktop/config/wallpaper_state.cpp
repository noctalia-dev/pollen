#include "config/wallpaper_state.h"

#include "core/files/resource_paths.h"
#include "util/file_utils.h"

#include <algorithm>
#include <filesystem>
#include <utility>

namespace noctalia::config {

  namespace {

    toml::table* ensureTable(toml::table& parent, std::string_view key) {
      if (auto* existing = parent[key].as_table()) {
        return existing;
      }
      parent.insert_or_assign(std::string(key), toml::table{});
      return parent[key].as_table();
    }

  } // namespace

  void WallpaperState::clear() {
    m_defaultPath.clear();
    m_lastPath.clear();
    m_monitorPaths.clear();
    m_favorites.clear();
  }

  void WallpaperState::loadFromTable(const toml::table& table) {
    clear();

    if (const auto* wpDefault = table["wallpaper"]["default"].as_table()) {
      if (auto v = (*wpDefault)["path"].value<std::string>()) {
        m_defaultPath = FileUtils::expandUserPath(*v).string();
      }
    }
    if (const auto* wpLast = table["wallpaper"]["last"].as_table()) {
      if (auto v = (*wpLast)["path"].value<std::string>()) {
        m_lastPath = FileUtils::expandUserPath(*v).string();
      }
    }
    if (const auto* monitors = table["wallpaper"]["monitors"].as_table()) {
      for (const auto& [key, value] : *monitors) {
        if (const auto* monTbl = value.as_table()) {
          if (auto v = (*monTbl)["path"].value<std::string>()) {
            m_monitorPaths[std::string(key.str())] = FileUtils::expandUserPath(*v).string();
          }
        }
      }
    }
    if (const auto* favorites = table["wallpaper"]["favorite"].as_array()) {
      for (const auto& node : *favorites) {
        const auto* favTbl = node.as_table();
        if (favTbl == nullptr) {
          continue;
        }
        WallpaperFavorite entry;
        if (auto path = (*favTbl)["path"].value<std::string>()) {
          entry.path = FileUtils::normalizeWallpaperPath(FileUtils::expandEnvVars(*path));
          entry.configuredPath = *path;
        }
        if (entry.path.empty()) {
          continue;
        }
        if (auto modeKey = (*favTbl)["theme_mode"].value<std::string>()) {
          if (auto parsed = enumFromKey(kThemeModes, *modeKey)) {
            entry.themeMode = parsed;
          }
        }
        if (auto sourceKey = (*favTbl)["palette_source"].value<std::string>()) {
          if (auto parsed = enumFromKey(kPaletteSources, *sourceKey)) {
            entry.paletteSource = parsed;
          }
        }
        if (auto v = (*favTbl)["builtin_palette"].value<std::string>()) {
          entry.builtinPalette = *v;
        }
        if (auto v = (*favTbl)["community_palette"].value<std::string>()) {
          entry.communityPalette = *v;
        }
        if (auto v = (*favTbl)["custom_palette"].value<std::string>()) {
          entry.customPalette = *v;
        }
        if (auto v = (*favTbl)["wallpaper_scheme"].value<std::string>()) {
          entry.wallpaperScheme = *v;
        }
        m_favorites.push_back(std::move(entry));
      }
    }
  }

  bool WallpaperState::hasConfigured() const {
    return !m_defaultPath.empty() || !m_lastPath.empty() || !m_monitorPaths.empty();
  }

  std::string WallpaperState::fallbackPath() const {
    if (hasConfigured()) {
      return {};
    }
    const auto path = paths::assetPath("noctalia-wallpaper.png");
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
      return {};
    }
    return path.string();
  }

  std::string WallpaperState::pathFor(const std::string& connectorName) const {
    if (const std::string bundled = fallbackPath(); !bundled.empty()) {
      return bundled;
    }
    if (auto it = m_monitorPaths.find(connectorName); it != m_monitorPaths.end()) {
      return it->second;
    }
    return m_defaultPath;
  }

  std::string WallpaperState::defaultPath() const {
    if (const std::string bundled = fallbackPath(); !bundled.empty()) {
      return bundled;
    }
    return m_defaultPath;
  }

  std::string WallpaperState::palettePath() const {
    if (const std::string bundled = fallbackPath(); !bundled.empty()) {
      return bundled;
    }
    return !m_lastPath.empty() ? m_lastPath : m_defaultPath;
  }

  ThemeConfig WallpaperState::themeFor(const ThemeConfig& baseTheme, std::string_view path) const {
    ThemeConfig theme = baseTheme;
    const auto* fav = favorite(path);
    if (fav == nullptr) {
      return theme;
    }
    if (fav->themeMode.has_value()) {
      theme.mode = *fav->themeMode;
    }
    if (!fav->paletteSource.has_value()) {
      return theme;
    }

    theme.source = *fav->paletteSource;
    switch (theme.source) {
    case PaletteSource::Builtin:
      if (!fav->builtinPalette.empty()) {
        theme.builtinPalette = fav->builtinPalette;
      }
      break;
    case PaletteSource::Wallpaper:
      if (!fav->wallpaperScheme.empty()) {
        theme.wallpaperScheme = fav->wallpaperScheme;
      }
      break;
    case PaletteSource::Community:
      if (!fav->communityPalette.empty()) {
        theme.communityPalette = fav->communityPalette;
      }
      break;
    case PaletteSource::Custom:
      if (!fav->customPalette.empty()) {
        theme.customPalette = fav->customPalette;
      }
      break;
    }
    return theme;
  }

  bool WallpaperState::isFavorite(std::string_view path) const { return favorite(path) != nullptr; }

  const WallpaperFavorite* WallpaperState::favorite(std::string_view path) const {
    const std::string normalized = FileUtils::normalizeWallpaperPath(path);
    for (const auto& entry : m_favorites) {
      if (entry.path == normalized) {
        return &entry;
      }
    }
    return nullptr;
  }

  bool WallpaperState::upsertFavorite(std::string path, const std::optional<WallpaperFavorite>& preset) {
    path = FileUtils::normalizeWallpaperPath(path);
    if (path.empty()) {
      return false;
    }
    const auto it = std::ranges::find(m_favorites, path, &WallpaperFavorite::path);
    WallpaperFavorite entry = preset.value_or(WallpaperFavorite{});
    entry.path = std::move(path);
    if (it == m_favorites.end()) {
      m_favorites.push_back(std::move(entry));
    } else {
      entry.configuredPath = it->configuredPath;
      *it = std::move(entry);
    }
    return true;
  }

  bool WallpaperState::removeFavorite(std::string_view path) {
    const std::string normalized = FileUtils::normalizeWallpaperPath(path);
    const auto before = m_favorites.size();
    std::erase_if(m_favorites, [&](const WallpaperFavorite& entry) { return entry.path == normalized; });
    return m_favorites.size() != before;
  }

  void WallpaperState::writeFavoritesToTable(toml::table& overridesTable) const {
    auto* wallpaperTbl = ensureTable(overridesTable, "wallpaper");
    toml::array favoritesArray;
    favoritesArray.reserve(m_favorites.size());
    for (const auto& entry : m_favorites) {
      toml::table tbl;
      tbl.insert("path", entry.configuredPath.empty() ? entry.path : entry.configuredPath);
      if (entry.themeMode.has_value()) {
        tbl.insert("theme_mode", std::string(enumToKey(kThemeModes, *entry.themeMode)));
      }
      if (entry.paletteSource.has_value()) {
        tbl.insert("palette_source", std::string(enumToKey(kPaletteSources, *entry.paletteSource)));
        switch (*entry.paletteSource) {
        case PaletteSource::Builtin:
          if (!entry.builtinPalette.empty()) {
            tbl.insert("builtin_palette", entry.builtinPalette);
          }
          break;
        case PaletteSource::Wallpaper:
          if (!entry.wallpaperScheme.empty()) {
            tbl.insert("wallpaper_scheme", entry.wallpaperScheme);
          }
          break;
        case PaletteSource::Community:
          if (!entry.communityPalette.empty()) {
            tbl.insert("community_palette", entry.communityPalette);
          }
          break;
        case PaletteSource::Custom:
          if (!entry.customPalette.empty()) {
            tbl.insert("custom_palette", entry.customPalette);
          }
          break;
        }
      }
      favoritesArray.push_back(std::move(tbl));
    }
    // An empty array also clears the last favorite inherited from a config file.
    wallpaperTbl->insert_or_assign("favorite", std::move(favoritesArray));
  }

  bool WallpaperState::writePathToTable(
      toml::table& overridesTable, const std::optional<std::string>& connectorName, const std::string& path,
      const std::vector<std::string>& allConnectors
  ) const {
    auto* wallpaperTbl = ensureTable(overridesTable, "wallpaper");
    const auto setMonitor = [&](const std::string& connector) {
      if (connector.empty()) {
        return false;
      }
      if (const auto it = m_monitorPaths.find(connector); it != m_monitorPaths.end() && it->second == path) {
        return false;
      }
      auto* monitors = ensureTable(*wallpaperTbl, "monitors");
      ensureTable(*monitors, connector)->insert_or_assign("path", path);
      return true;
    };

    bool changed = false;
    if (connectorName.has_value()) {
      changed = setMonitor(*connectorName);
    } else {
      for (const auto& connector : allConnectors) {
        changed |= setMonitor(connector);
      }
      if (m_defaultPath != path) {
        ensureTable(*wallpaperTbl, "default")->insert_or_assign("path", path);
        changed = true;
      }
    }
    if (m_lastPath != path) {
      ensureTable(*wallpaperTbl, "last")->insert_or_assign("path", path);
      changed = true;
    }
    return changed;
  }

  void WallpaperState::applyPath(
      const std::optional<std::string>& connectorName, const std::string& path,
      const std::vector<std::string>& allConnectors
  ) {
    if (connectorName.has_value()) {
      m_monitorPaths[*connectorName] = path;
    } else {
      for (const auto& connector : allConnectors) {
        if (!connector.empty()) {
          m_monitorPaths[connector] = path;
        }
      }
      m_defaultPath = path;
    }
    m_lastPath = path;
  }

} // namespace noctalia::config
