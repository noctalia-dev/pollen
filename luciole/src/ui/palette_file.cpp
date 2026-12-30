#include "ui/palette_file.h"

#include "fs/xdg_dirs.h"
#include "render/core/color.h"

#include <utility>

Palette luciole::defaultPalette(ColorScheme scheme) {
  if (scheme == ColorScheme::Light) {
    return {
        .primary = hex("#373f97"),
        .onPrimary = hex("#ffffff"),
        .primaryContainer = hex("#5058b1"),
        .onPrimaryContainer = hex("#d8d9ff"),
        .secondary = hex("#595c80"),
        .onSecondary = hex("#ffffff"),
        .secondaryContainer = hex("#d2d4fe"),
        .onSecondaryContainer = hex("#585a7f"),
        .tertiary = hex("#732b70"),
        .onTertiary = hex("#ffffff"),
        .tertiaryContainer = hex("#8f448a"),
        .onTertiaryContainer = hex("#ffcdf5"),
        .error = hex("#ba1a1a"),
        .onError = hex("#ffffff"),
        .errorContainer = hex("#ffdad6"),
        .onErrorContainer = hex("#93000a"),
        .surface = hex("#fbf8ff"),
        .onSurface = hex("#1b1b21"),
        .onSurfaceVariant = hex("#464652"),
        .surfaceContainerLow = hex("#f5f2fb"),
        .surfaceContainer = hex("#efecf5"),
        .surfaceContainerHigh = hex("#eae7ef"),
        .surfaceContainerHighest = hex("#e4e1e9"),
        .outlineVariant = hex("#c6c5d3"),
        .shadow = hex("#000000"),
        .scrim = hex("#000000"),
    };
  }
  return ui::defaultDarkPalette();
}

std::filesystem::path luciole::palettePath() { return configHome() / "luciole" / "colors.toml"; }

ui::TomlPalette luciole::paletteFile(ColorScheme scheme) {
  switch (scheme) {
  case ColorScheme::Light:
    return {.base = defaultPalette(scheme), .section = "light"};
  case ColorScheme::Dark:
    return {.section = "dark"};
  case ColorScheme::Auto:
    return {};
  }
  std::unreachable();
}
