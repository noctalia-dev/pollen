#pragma once

#include "config/toml.h" // IWYU pragma: keep
#include "config/types/theme.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace noctalia::config {

  // Owns resolved wallpaper paths (default, last, per-connector) and wallpaper favorites
  // extracted from the merged TOML config/overrides tables.
  class WallpaperState {
  public:
    void clear();
    void loadFromTable(const toml::table& table);

    bool hasConfigured() const;
    std::string fallbackPath() const;
    std::string pathFor(const std::string& connectorName) const;
    std::string defaultPath() const;
    std::string palettePath() const;

    const std::string& rawDefaultPath() const noexcept { return m_defaultPath; }
    const std::string& rawLastPath() const noexcept { return m_lastPath; }
    const std::unordered_map<std::string, std::string>& monitorPaths() const noexcept { return m_monitorPaths; }

    ThemeConfig themeFor(const ThemeConfig& baseTheme, std::string_view path) const;

    const std::vector<WallpaperFavorite>& favorites() const noexcept { return m_favorites; }
    bool isFavorite(std::string_view path) const;
    const WallpaperFavorite* favorite(std::string_view path) const;
    bool upsertFavorite(std::string path, const std::optional<WallpaperFavorite>& preset);
    bool removeFavorite(std::string_view path);
    void writeFavoritesToTable(toml::table& overridesTable) const;

    // Writes the requested wallpaper path change into overridesTable; returns true if anything changed.
    bool writePathToTable(
        toml::table& overridesTable, const std::optional<std::string>& connectorName, const std::string& path,
        const std::vector<std::string>& allConnectors
    ) const;
    void applyPath(
        const std::optional<std::string>& connectorName, const std::string& path,
        const std::vector<std::string>& allConnectors
    );

  private:
    std::string m_defaultPath;
    std::string m_lastPath;
    std::unordered_map<std::string, std::string> m_monitorPaths;
    std::vector<WallpaperFavorite> m_favorites;
  };

} // namespace noctalia::config
