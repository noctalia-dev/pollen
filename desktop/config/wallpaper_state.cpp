#include "config/wallpaper_state.h"

#include "core/files/resource_paths.h"
#include "util/file_utils.h"

#include <filesystem>

namespace pollen::desktop::config {

  void WallpaperState::clear() {
    m_defaultPath.clear();
    m_lastPath.clear();
    m_monitorPaths.clear();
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
  }

  bool WallpaperState::hasConfigured() const {
    return !m_defaultPath.empty() || !m_lastPath.empty() || !m_monitorPaths.empty();
  }

  std::string WallpaperState::fallbackPath() const {
    if (hasConfigured()) {
      return {};
    }
    const auto path = paths::assetPath("pollen-wallpaper.png");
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

} // namespace pollen::desktop::config
