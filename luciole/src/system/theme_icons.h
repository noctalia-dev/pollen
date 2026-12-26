#pragma once

#include <string>
#include <vector>

namespace luciole {
  struct ThemedIcon {
    std::string name;
    std::string context;
  };

  // Worker only: walks the active theme and its fallbacks once per generation.
  std::vector<ThemedIcon> listThemeIcons();
} // namespace luciole
