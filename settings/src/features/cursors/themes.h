#pragma once

#include "render/core/rgba_image.h"

#include <glib.h>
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

  // Returns an owned array of login cursor frames, or an empty array to clear the shared pointer.
  GVariant* loginFrames(std::string_view selected, int size);
  Themes installed(std::string_view selected);
  std::set<int> sizes(std::string_view selected);
} // namespace pollen::cursors
