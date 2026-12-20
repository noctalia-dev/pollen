#pragma once

#include "theme/fixed_palette.h"

#include <span>
#include <string_view>

namespace pollen::desktop::theme {

  struct FixedPaletteMode {
    FixedPalette palette;
    TerminalPalette terminal;
  };

  struct BuiltinPalette {
    std::string_view name;
    FixedPaletteMode dark;
    FixedPaletteMode light;
  };

  std::span<const BuiltinPalette> builtinPalettes();

  const BuiltinPalette* findBuiltinPalette(std::string_view name);

} // namespace pollen::desktop::theme
