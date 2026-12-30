#pragma once

#include "ui/palette.h"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace ui {
  Palette defaultDarkPalette();

  // A palette file can override individual roles. A missing file restores the base.
  // [colors] follows the active scheme. Optional [light] and [dark] sections can pin one.
  struct TomlPalette {
    Palette base = defaultDarkPalette();
    std::string_view section = "colors";

    std::expected<Palette, std::string> parse(std::string_view text, std::string_view source) const;
    std::expected<Palette, std::string> load(const std::filesystem::path& path) const;
  };
} // namespace ui
