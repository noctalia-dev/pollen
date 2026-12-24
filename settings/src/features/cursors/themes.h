#pragma once

#include "render/core/rgba_image.h"

#include <filesystem>
#include <string>
#include <vector>

namespace pollen::cursors {
  struct Theme {
    std::string id, label;
    std::filesystem::path directory;
  };

  std::vector<Theme> installed();
  std::vector<RgbaImage> samples(const std::vector<Theme>& themes, const std::string& selected);
} // namespace pollen::cursors
