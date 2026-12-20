#include "render/core/color.h"
#include "theme/fixed_palette.h"
namespace pollen::desktop::theme {

  namespace {

    ::Color tokenToColor(const TokenMap& tokens, std::string_view key) {
      auto it = tokens.find(std::string(key));
      if (it == tokens.end()) {
        return hex("#ff00ff");
      }
      return rgbHex(it->second & 0x00FFFFFFU);
    }

    ::Color& directColorSlot(TerminalPalette& terminal, std::string_view key) {
      if (key == kTerminalForegroundJsonKey) {
        return terminal.foreground;
      }
      if (key == kTerminalBackgroundJsonKey) {
        return terminal.background;
      }
      if (key == kTerminalCursorJsonKey) {
        return terminal.cursor;
      }
      if (key == kTerminalCursorTextJsonKey) {
        return terminal.cursorText;
      }
      if (key == kTerminalSelectionFgJsonKey) {
        return terminal.selectionFg;
      }
      return terminal.selectionBg;
    }

    void setAnsiColor(TerminalAnsiColors& colors, std::string_view jsonKey, const ::Color& color) {
      if (jsonKey == kTerminalBlackJsonKey) {
        colors.black = color;
      } else if (jsonKey == kTerminalRedJsonKey) {
        colors.red = color;
      } else if (jsonKey == kTerminalGreenJsonKey) {
        colors.green = color;
      } else if (jsonKey == kTerminalYellowJsonKey) {
        colors.yellow = color;
      } else if (jsonKey == kTerminalBlueJsonKey) {
        colors.blue = color;
      } else if (jsonKey == kTerminalMagentaJsonKey) {
        colors.magenta = color;
      } else if (jsonKey == kTerminalCyanJsonKey) {
        colors.cyan = color;
      } else {
        colors.white = color;
      }
    }
  } // namespace

  FixedPalette fixedPaletteFromTokens(const TokenMap& t) {
    return FixedPalette{
        .primary = tokenToColor(t, "primary"),
        .onPrimary = tokenToColor(t, "on_primary"),
        .secondary = tokenToColor(t, "secondary"),
        .onSecondary = tokenToColor(t, "on_secondary"),
        .tertiary = tokenToColor(t, "tertiary"),
        .onTertiary = tokenToColor(t, "on_tertiary"),
        .error = tokenToColor(t, "error"),
        .onError = tokenToColor(t, "on_error"),
        .surface = tokenToColor(t, "surface"),
        .onSurface = tokenToColor(t, "on_surface"),
        .surfaceContainer = tokenToColor(t, "surface_container"),
        .onSurfaceVariant = tokenToColor(t, "on_surface_variant"),
        .outlineVariant = tokenToColor(t, "outline_variant"),
        .hover = tokenToColor(t, "hover"),
        .onHover = tokenToColor(t, "on_hover"),
    };
  }

  ::Palette mapGeneratedPaletteMode(const TokenMap& t) {
    return ::Palette{
        .primary = tokenToColor(t, "primary"),
        .onPrimary = tokenToColor(t, "on_primary"),
        .primaryContainer = tokenToColor(t, "primary_container"),
        .onPrimaryContainer = tokenToColor(t, "on_primary_container"),
        .secondary = tokenToColor(t, "secondary"),
        .onSecondary = tokenToColor(t, "on_secondary"),
        .secondaryContainer = tokenToColor(t, "secondary_container"),
        .onSecondaryContainer = tokenToColor(t, "on_secondary_container"),
        .tertiary = tokenToColor(t, "tertiary"),
        .onTertiary = tokenToColor(t, "on_tertiary"),
        .tertiaryContainer = tokenToColor(t, "tertiary_container"),
        .onTertiaryContainer = tokenToColor(t, "on_tertiary_container"),
        .error = tokenToColor(t, "error"),
        .onError = tokenToColor(t, "on_error"),
        .errorContainer = tokenToColor(t, "error_container"),
        .onErrorContainer = tokenToColor(t, "on_error_container"),
        .surface = tokenToColor(t, "surface"),
        .onSurface = tokenToColor(t, "on_surface"),
        .onSurfaceVariant = tokenToColor(t, "on_surface_variant"),
        .surfaceContainerLow = tokenToColor(t, "surface_container_low"),
        .surfaceContainer = tokenToColor(t, "surface_container"),
        .surfaceContainerHigh = tokenToColor(t, "surface_container_high"),
        .surfaceContainerHighest = tokenToColor(t, "surface_container_highest"),
        .outlineVariant = tokenToColor(t, "outline_variant"),
        .shadow = tokenToColor(t, "shadow"),
        .scrim = tokenToColor(t, "scrim"),
        .hover = tokenToColor(t, "hover"),
        .onHover = tokenToColor(t, "on_hover"),
    };
  }

  TerminalPalette terminalPaletteFromTokens(const TokenMap& tokens) {
    TerminalPalette terminal{};
    for (const auto& group : kTerminalAnsiGroupTokenKeys) {
      TerminalAnsiColors& colors = group.jsonKey == kTerminalBrightJsonKey ? terminal.bright : terminal.normal;
      for (const auto key : kTerminalAnsiColorJsonKeys) {
        std::string tokenKey(group.tokenPrefix);
        tokenKey.push_back('_');
        tokenKey.append(key);
        setAnsiColor(colors, key, tokenToColor(tokens, tokenKey));
      }
    }
    for (const auto& key : kTerminalDirectColorTokenKeys) {
      directColorSlot(terminal, key.jsonKey) = tokenToColor(tokens, key.tokenKey);
    }
    return terminal;
  }

} // namespace pollen::desktop::theme
