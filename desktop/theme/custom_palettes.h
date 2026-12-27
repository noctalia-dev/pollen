#pragma once

#include "pollen-desktop-ipc/community_palettes.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::theme {

  struct GeneratedPalette;

  std::filesystem::path customPaletteDir();
  // A name from the configuration cannot leave the palette directory.
  std::filesystem::path customPalettePath(std::string_view name);
  // The palettes in the directory, named after their files and sorted by name. Files that do not load are skipped.
  std::vector<ipc::community::Palette> availableCustomPalettes();

  std::string suggestCustomPaletteName(std::string_view wallpaperPath, std::string_view scheme);
  std::string allocateCustomPaletteName(std::string_view wallpaperPath, std::string_view scheme);
  [[nodiscard]] bool saveCustomPaletteFromGenerated(
      std::string_view name, const GeneratedPalette& palette, std::string* errorOut = nullptr
  );

} // namespace pollen::desktop::theme
