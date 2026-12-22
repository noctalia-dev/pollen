#pragma once

#include "theme/builtin_palettes.h"

#include <expected>
#include <filesystem>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace pollen::desktop::theme {

  // Palette JSON (community, custom, and `pollen-desktop theme --theme-json` files) states its format in a top-level
  // integer "version". Version 3 dropped the `hover` and `on_hover` keys of version 2, which readers ignore.
  inline constexpr int kOldestPaletteFormatVersion = 2;
  inline constexpr int kPaletteFormatVersion = 3;
  inline constexpr std::string_view kPaletteVersionJsonKey = "version";

  // An error unless "version" is a supported format version.
  std::expected<void, std::string> checkPaletteVersion(const nlohmann::json& root);

  struct ParsedPaletteFile {
    FixedPaletteMode dark;
    FixedPaletteMode light;
  };

  // Loads a community or custom palette file. Missing colors read as transparent black, as before.
  std::optional<ParsedPaletteFile> parsePaletteFile(const std::filesystem::path& path);

} // namespace pollen::desktop::theme
