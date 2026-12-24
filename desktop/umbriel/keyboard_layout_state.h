#pragma once

#include <string>
#include <vector>

struct KeyboardLayoutState {
  std::vector<std::string> names;
  int currentIndex = -1;

  const std::string& currentName() const { return names.at(static_cast<std::size_t>(currentIndex)); }
  bool operator==(const KeyboardLayoutState&) const = default;
};
