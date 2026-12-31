#pragma once

#include "model/directory_options.h"
#include "ui/toml_palette.h"

#include <filesystem>

namespace luciole {
  // The built-in palette: light for ColorScheme::Light, dark otherwise.
  Palette defaultPalette(ColorScheme scheme);
  // $XDG_CONFIG_HOME/luciole/colors.toml
  std::filesystem::path palettePath();
  ui::TomlPalette paletteFile(ColorScheme scheme);
} // namespace luciole
