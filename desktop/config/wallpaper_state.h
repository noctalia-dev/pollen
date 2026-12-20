#pragma once

#include "config/toml.h" // IWYU pragma: keep

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace pollen::desktop::config {

  // Default, last and per-connector wallpaper paths from the merged config and overrides.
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
  };

} // namespace pollen::desktop::config
