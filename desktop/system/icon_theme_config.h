#pragma once

#include "system/icon_resolver.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Icon theme discovery and index.theme parsing (shared by IconResolver).
namespace icon_theme {

  std::vector<std::string> splitList(std::string_view value, char separator);

  // Returns theme name candidates in priority order: GSettings, GTK3 settings.ini, GTK4 settings.ini.
  std::vector<std::string> readGtkThemeCandidates();

  // True when the first index.theme for `themeName` sets FollowsColorScheme=true.
  bool themeFollowsColorScheme(const std::vector<std::string>& baseDirs, const std::string& themeName);

  // Parse index.theme and return (subdir entries sorted by preference, parent theme names).
  std::pair<std::vector<IconSearchDir>, std::vector<std::string>> parseIndexTheme(const std::string& themeRoot);

} // namespace icon_theme
