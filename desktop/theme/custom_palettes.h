#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::theme {

  struct AvailablePalette {
    struct PreviewMode {
      std::string surface;
      std::vector<std::string> accents;
    };

    struct Preview {
      PreviewMode dark;
      PreviewMode light;
    };

    std::string name;
    std::string md5;
    std::string base;
    Preview preview = {};
  };

  struct GeneratedPalette;

  std::filesystem::path customPaletteDir();
  std::filesystem::path customPalettePath(std::string_view nameOrPath);
  std::vector<AvailablePalette> availableCustomPalettes();

  std::string suggestCustomPaletteName(std::string_view wallpaperPath, std::string_view scheme);
  std::string allocateCustomPaletteName(std::string_view wallpaperPath, std::string_view scheme);
  [[nodiscard]] bool saveCustomPaletteFromGenerated(
      std::string_view name, const GeneratedPalette& palette, std::string* errorOut = nullptr
  );

} // namespace pollen::desktop::theme
