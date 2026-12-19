#pragma once

#include "config/types/enum_option.h"
#include "config/widget_setting_value.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

enum class PaletteSource : std::uint8_t {
  Builtin = 0,
  Wallpaper = 1,
  Community = 2,
  Custom = 3,
};

constexpr EnumOption<PaletteSource> kPaletteSources[] = {
    {PaletteSource::Builtin, "builtin", "settings.options.theme.source.built-in"},
    {PaletteSource::Wallpaper, "wallpaper", "settings.options.theme.source.wallpaper"},
    {PaletteSource::Community, "community", "settings.options.theme.source.community"},
    {PaletteSource::Custom, "custom", "settings.options.theme.source.custom"},
};

enum class ThemeMode : std::uint8_t {
  Dark = 0,
  Light = 1,
  Auto = 2,
};

constexpr EnumOption<ThemeMode> kThemeModes[] = {
    {ThemeMode::Dark, "dark", "settings.options.theme.mode.dark"},
    {ThemeMode::Light, "light", "settings.options.theme.mode.light"},
    {ThemeMode::Auto, "auto", "common.states.auto"},
};

// Noctalia's own light/dark mode. `follow` tracks [theme].mode, which always drives apps
// (templates and the GTK color scheme); the other values pin the shell independently.
enum class ShellThemeMode : std::uint8_t {
  Follow = 0,
  Dark = 1,
  Light = 2,
  Auto = 3,
};

constexpr EnumOption<ShellThemeMode> kShellThemeModes[] = {
    {ShellThemeMode::Follow, "follow", "settings.options.theme.shell-mode.follow"},
    {ShellThemeMode::Dark, "dark", "settings.options.theme.mode.dark"},
    {ShellThemeMode::Light, "light", "settings.options.theme.mode.light"},
    {ShellThemeMode::Auto, "auto", "common.states.auto"},
};

// How wallpaper-generated themes pick their ANSI colors. `palette` takes them from the scheme
// roles so they match the wallpaper; `standard` keeps canonical red, green, yellow hues.
enum class TerminalColors : std::uint8_t {
  Palette = 0,
  Standard = 1,
};

constexpr EnumOption<TerminalColors> kTerminalColorsOptions[] = {
    {TerminalColors::Palette, "palette", "settings.options.theme.terminal-colors.palette"},
    {TerminalColors::Standard, "standard", "settings.options.theme.terminal-colors.standard"},
};

struct WallpaperFavorite {
  std::string path; // Expanded and normalized; the identity used for matching.
  // Path as written in config (may contain ~ or $VAR), written back on save so favorites stay portable.
  // Empty for favorites added at runtime.
  std::string configuredPath;
  std::optional<ThemeMode> themeMode;
  std::optional<PaletteSource> paletteSource;
  std::string builtinPalette;
  std::string communityPalette;
  std::string customPalette;
  std::string wallpaperScheme;

  bool operator==(const WallpaperFavorite&) const = default;
};

struct ThemeConfig {
  struct TemplateColorConfig {
    std::string name;
    std::string color;
    std::string color_dark;
    std::string color_light;
    bool blend = true;

    bool operator==(const TemplateColorConfig&) const = default;
  };

  struct TemplateInputPathModesConfig {
    std::string dark;
    std::string light;

    bool operator==(const TemplateInputPathModesConfig&) const = default;
  };

  struct TemplateCompareColorConfig {
    std::string name;
    std::string color;

    bool operator==(const TemplateCompareColorConfig&) const = default;
  };

  struct UserTemplateConfig {
    std::string id;
    bool enabled = true;
    std::string inputPath;
    std::optional<TemplateInputPathModesConfig> inputPathModes;
    std::vector<std::string> outputPaths;
    std::string outputPathDynamic;
    std::string requiresPath;
    std::string compareTo;
    std::vector<TemplateCompareColorConfig> colorsToCompare;
    std::string preHook;
    std::string postHook;
    std::string postAction;
    int index = 0;
    // False runs post_hook inline, serialized against other hooks of the same run.
    bool hookAsync = true;

    bool operator==(const UserTemplateConfig&) const = default;
  };

  struct TemplatesConfig {
    bool enableBuiltinTemplates = true;
    std::vector<std::string> builtinIds;
    bool enableCommunityTemplates = true;
    std::vector<std::string> communityIds;
    std::vector<TemplateColorConfig> customColors;
    std::vector<UserTemplateConfig> userTemplates;

    bool operator==(const TemplatesConfig&) const = default;
  };

  PaletteSource source = PaletteSource::Builtin;
  std::string builtinPalette = "Noctalia";
  std::string communityPalette = "Oxocarbon";
  std::string customPalette;
  std::string wallpaperScheme = "m3-content";
  ThemeMode mode = ThemeMode::Dark;
  ShellThemeMode shellMode = ShellThemeMode::Follow;
  bool pureBlackDark = false;
  TerminalColors terminalColors = TerminalColors::Palette;
  bool syncColorScheme = true;
  TemplatesConfig templates;

  bool operator==(const ThemeConfig&) const = default;
};

// The theme mode Noctalia's own surfaces run in, still expressed as a ThemeMode so `auto`
// keeps resolving against the day/night schedule.
constexpr ThemeMode shellThemeMode(const ThemeConfig& theme) noexcept {
  switch (theme.shellMode) {
  case ShellThemeMode::Dark:
    return ThemeMode::Dark;
  case ShellThemeMode::Light:
    return ThemeMode::Light;
  case ShellThemeMode::Auto:
    return ThemeMode::Auto;
  case ShellThemeMode::Follow:
    break;
  }
  return theme.mode;
}
