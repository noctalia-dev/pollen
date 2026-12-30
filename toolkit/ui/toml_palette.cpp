#include "ui/toml_palette.h"

#include <format>
#include <fstream>
#include <sstream>
#include <toml++/toml.hpp>

Palette ui::defaultDarkPalette() {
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

std::expected<Palette, std::string> ui::TomlPalette::parse(std::string_view text, std::string_view source) const {
  toml::table table;
  try {
    table = toml::parse(text, source);
  } catch (const toml::parse_error& error) {
    return std::unexpected(
        std::format("{}:{}: {}", source, error.source().begin.line, std::string_view(error.description()))
    );
  }
  Palette result = base;
  const auto* colors = table[section].as_table();
  if (colors == nullptr) {
    if (section == "colors") {
      return std::unexpected(std::format("{}: missing [colors] table", source));
    }
    return result;
  }
  for (const auto& [key, node] : *colors) {
    const auto role = colorRoleFromToken(key.str());
    if (!role) {
      continue; // Generated palettes have more tokens than the toolkit uses.
    }
    const auto* value = node.as_string();
    Color color;
    if (value == nullptr || !tryParseHexColor(value->get(), color)) {
      return std::unexpected(
          std::format("{}: {}.{} must be a hex color such as \"#1a1a39\"", source, section, key.str())
      );
    }
    colorForRole(result, *role) = color;
  }
  return result;
}

std::expected<Palette, std::string> ui::TomlPalette::load(const std::filesystem::path& path) const {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    std::error_code error;
    if (!std::filesystem::exists(path, error) && !error) {
      return base;
    }
    return std::unexpected(std::format("{}: cannot be read", path.string()));
  }
  std::ostringstream text;
  text << file.rdbuf();
  return parse(text.str(), path.string());
}
