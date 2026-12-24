#pragma once

#include "icons/icon_resolver.h"

#include <string>
#include <utility>
#include <vector>

// Icon theme discovery and index.theme parsing (shared by IconResolver).
namespace icon_theme {

  // User data, legacy ~/.icons and system icon directories, in resolver order.
  std::vector<std::string> baseDirs();

  // True when the first index.theme for `themeName` sets FollowsColorScheme=true.
  bool themeFollowsColorScheme(const std::vector<std::string>& baseDirs, const std::string& themeName);

  // Parse index.theme and return (subdir entries sorted by preference, parent theme names).
  std::pair<std::vector<IconSearchDir>, std::vector<std::string>> parseIndexTheme(const std::string& themeRoot);

} // namespace icon_theme
