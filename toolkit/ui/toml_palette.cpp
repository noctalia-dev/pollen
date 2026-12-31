#include "ui/toml_palette.h"

#include <format>
#include <fstream>
#include <sstream>
#include <toml++/toml.hpp>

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
