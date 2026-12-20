#pragma once

#include "config/config_types.h"
#include "ui/controls/color_swatch_preview.h"

namespace pollen::desktop::theme {
  struct AvailablePalette;
  struct BuiltinPalette;
} // namespace pollen::desktop::theme

// Swatch strips shown next to palette names in pickers. Light mode previews the light variant; every other mode,
// including Auto, previews the dark one.
ColorSwatchPreview builtinPaletteSwatchPreview(const pollen::desktop::theme::BuiltinPalette& entry, ThemeMode mode);
// Community and custom palettes carry preview metadata; a palette without a light preview falls back to its dark one.
ColorSwatchPreview availablePaletteSwatchPreview(const pollen::desktop::theme::AvailablePalette& entry, ThemeMode mode);
