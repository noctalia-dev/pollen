#include "ui/palette_file.h"

#include "fs/xdg_dirs.h"
#include "render/core/color.h"

#include <format>
#include <fstream>
#include <sstream>
#include <toml++/toml.hpp>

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
  return {
      .primary = hex("#bec2ff"),
      .onPrimary = hex("#1c247e"),
      .primaryContainer = hex("#5058b1"),
      .onPrimaryContainer = hex("#d8d9ff"),
      .secondary = hex("#c1c3ed"),
      .onSecondary = hex("#2b2e4f"),
      .secondaryContainer = hex("#414467"),
      .onSecondaryContainer = hex("#b0b2db"),
      .tertiary = hex("#ffaaf4"),
      .onTertiary = hex("#560f56"),
      .tertiaryContainer = hex("#8f448a"),
      .onTertiaryContainer = hex("#ffcdf5"),
      .error = hex("#ffb4ab"),
      .onError = hex("#690005"),
      .errorContainer = hex("#93000a"),
      .onErrorContainer = hex("#ffdad6"),
      .surface = hex("#131319"),
      .onSurface = hex("#e4e1e9"),
      .onSurfaceVariant = hex("#c6c5d3"),
      .surfaceContainerLow = hex("#1b1b21"),
      .surfaceContainer = hex("#1f1f25"),
      .surfaceContainerHigh = hex("#292930"),
      .surfaceContainerHighest = hex("#34343a"),
      .outlineVariant = hex("#464652"),
      .shadow = hex("#000000"),
      .scrim = hex("#000000"),
  };
}

std::filesystem::path luciole::palettePath() { return configHome() / "luciole" / "colors.toml"; }

std::expected<Palette, std::string>
luciole::parsePalette(std::string_view text, std::string_view source, ColorScheme scheme) {
  toml::table table;
  try {
    table = toml::parse(text, source);
  } catch (const toml::parse_error& error) {
    return std::unexpected(
        std::format("{}:{}: {}", source, error.source().begin.line, std::string_view(error.description()))
    );
  }
  const std::string_view name = scheme == ColorScheme::Dark ? "dark"
      : scheme == ColorScheme::Light                        ? "light"
                                                            : "colors";
  Palette result = defaultPalette(scheme);
  const auto* colors = table[name].as_table();
  if (colors == nullptr) {
    if (scheme == ColorScheme::Auto) {
      return std::unexpected(std::format("{}: missing [colors] table", source)); // check-i18n:ignore-line
    }
    return result;
  }
  for (const auto& [key, node] : *colors) {
    const auto role = colorRoleFromToken(key.str());
    if (!role) {
      continue; // Noctalia exposes more tokens than the toolkit uses.
    }
    const auto* value = node.as_string();
    Color color;
    if (value == nullptr || !tryParseHexColor(value->get(), color)) {
      return std::unexpected(
          std::format(
              "{}: {}.{} must be a hex color such as \"#1a1a39\"", // check-i18n:ignore-line
              source, name, key.str()
          )
      );
    }
    colorForRole(result, *role) = color;
  }
  return result;
}

std::expected<Palette, std::string> luciole::loadPalette(const std::filesystem::path& path, ColorScheme scheme) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    std::error_code error;
    if (!std::filesystem::exists(path, error) && !error) {
      return defaultPalette(scheme);
    }
    return std::unexpected(std::format("{}: cannot be read", path.string())); // check-i18n:ignore-line
  }
  std::ostringstream text;
  text << file.rdbuf();
  return parsePalette(text.str(), path.string(), scheme);
}
