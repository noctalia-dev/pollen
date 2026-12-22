#include "theme/fixed_palette_json.h"

#include "core/log.h"
#include "render/core/color.h"

#include <array>
#include <exception>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <utility>

namespace pollen::desktop::theme {

  namespace {

    constexpr auto kLog = Logger("theme");

    // Returns transparent black if the key is missing or the value is not a hex string.
    ::Color readColorField(const nlohmann::json& obj, std::string_view key) {
      const auto it = obj.find(key);
      if (it == obj.end() || !it->is_string()) {
        return ::Color{};
      }
      try {
        return hex(it->get<std::string>());
      } catch (const std::exception&) {
        return ::Color{};
      }
    }

    FixedPalette readPaletteJson(const nlohmann::json& obj) {
      FixedPalette palette{};
      for (const auto& [key, field] : kFixedPaletteJsonKeys) {
        palette.*field = readColorField(obj, key);
      }
      return palette;
    }

    TerminalAnsiColors readAnsiJson(const nlohmann::json& obj) {
      return TerminalAnsiColors{
          .black = readColorField(obj, kTerminalBlackJsonKey),
          .red = readColorField(obj, kTerminalRedJsonKey),
          .green = readColorField(obj, kTerminalGreenJsonKey),
          .yellow = readColorField(obj, kTerminalYellowJsonKey),
          .blue = readColorField(obj, kTerminalBlueJsonKey),
          .magenta = readColorField(obj, kTerminalMagentaJsonKey),
          .cyan = readColorField(obj, kTerminalCyanJsonKey),
          .white = readColorField(obj, kTerminalWhiteJsonKey),
      };
    }

    TerminalPalette readTerminalJson(const nlohmann::json& obj) {
      TerminalPalette tp{};
      if (auto it = obj.find(kTerminalNormalJsonKey); it != obj.end() && it->is_object()) {
        tp.normal = readAnsiJson(*it);
      }
      if (auto it = obj.find(kTerminalBrightJsonKey); it != obj.end() && it->is_object()) {
        tp.bright = readAnsiJson(*it);
      }
      tp.foreground = readColorField(obj, kTerminalForegroundJsonKey);
      tp.background = readColorField(obj, kTerminalBackgroundJsonKey);
      tp.selectionFg = readColorField(obj, kTerminalSelectionFgJsonKey);
      tp.selectionBg = readColorField(obj, kTerminalSelectionBgJsonKey);
      tp.cursorText = readColorField(obj, kTerminalCursorTextJsonKey);
      tp.cursor = readColorField(obj, kTerminalCursorJsonKey);
      return tp;
    }

    std::optional<TerminalPalette> readModeTerminalJson(const nlohmann::json& obj) {
      auto it = obj.find(kTerminalJsonKey);
      if (it == obj.end() || !it->is_object()) {
        return std::nullopt;
      }
      return readTerminalJson(*it);
    }

  } // namespace

  std::expected<void, std::string> checkPaletteVersion(const nlohmann::json& root) {
    const auto it = root.find(kPaletteVersionJsonKey);
    if (it == root.end()
        || !it->is_number_integer()
        || *it < kOldestPaletteFormatVersion
        || *it > kPaletteFormatVersion) {
      return std::unexpected(
          std::format(
              R"(palette "version" must be between {} and {})", kOldestPaletteFormatVersion, kPaletteFormatVersion
          )
      );
    }
    return {};
  }

  std::optional<ParsedPaletteFile> parsePaletteFile(const std::filesystem::path& path) {
    try {
      std::ifstream in(path);
      if (!in) {
        return std::nullopt;
      }
      std::stringstream buf;
      buf << in.rdbuf();
      auto root = nlohmann::json::parse(buf.str());
      if (!root.is_object()) {
        return std::nullopt;
      }
      if (const auto version = checkPaletteVersion(root); !version) {
        kLog.warn("palette '{}': {}", path.string(), version.error());
        return std::nullopt;
      }
      ParsedPaletteFile out{};
      if (auto it = root.find("dark"); it != root.end() && it->is_object()) {
        out.dark.palette = readPaletteJson(*it);
        if (auto terminal = readModeTerminalJson(*it)) {
          out.dark.terminal = *terminal;
        } else {
          return std::nullopt;
        }
      } else {
        return std::nullopt;
      }
      if (auto it = root.find("light"); it != root.end() && it->is_object()) {
        out.light.palette = readPaletteJson(*it);
        if (auto terminal = readModeTerminalJson(*it)) {
          out.light.terminal = *terminal;
        } else {
          return std::nullopt;
        }
      } else {
        out.light = out.dark;
      }
      return out;
    } catch (const std::exception& e) {
      kLog.warn("failed to parse community palette '{}': {}", path.string(), e.what());
      return std::nullopt;
    }
  }

} // namespace pollen::desktop::theme
