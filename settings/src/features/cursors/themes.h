#pragma once

#include "render/core/rgba_image.h"

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::cursors {
  struct Themes {
    std::map<std::string, std::string> choices;
    std::string current;
    std::vector<RgbaImage> samples;
  };

  Themes installed(std::string_view selected);
  std::set<int> sizes(std::string_view selected);
} // namespace pollen::cursors
