#pragma once

#include "render/core/color.h"
#include "ui/signal.h"
#include "ui/style.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

enum class ColorRole : std::uint8_t {
  Primary,
  OnPrimary,
  PrimaryContainer,
  OnPrimaryContainer,
  Secondary,
  OnSecondary,
  SecondaryContainer,
  OnSecondaryContainer,
  Tertiary,
  OnTertiary,
  TertiaryContainer,
  OnTertiaryContainer,
  Error,
  OnError,
  ErrorContainer,
  OnErrorContainer,
  Surface,
  OnSurface,
  OnSurfaceVariant,
  SurfaceContainerLow,
  SurfaceContainer,
  SurfaceContainerHigh,
  SurfaceContainerHighest,
  OutlineVariant,
  Shadow,
  Scrim,
};

struct ColorRoleToken {
  ColorRole role;
  std::string_view token;
};

inline constexpr std::array<ColorRoleToken, 26> kColorRoleTokens = {{
    {ColorRole::Primary, "primary"},
    {ColorRole::OnPrimary, "on_primary"},
    {ColorRole::PrimaryContainer, "primary_container"},
    {ColorRole::OnPrimaryContainer, "on_primary_container"},
    {ColorRole::Secondary, "secondary"},
    {ColorRole::OnSecondary, "on_secondary"},
    {ColorRole::SecondaryContainer, "secondary_container"},
    {ColorRole::OnSecondaryContainer, "on_secondary_container"},
    {ColorRole::Tertiary, "tertiary"},
    {ColorRole::OnTertiary, "on_tertiary"},
    {ColorRole::TertiaryContainer, "tertiary_container"},
    {ColorRole::OnTertiaryContainer, "on_tertiary_container"},
    {ColorRole::Error, "error"},
    {ColorRole::OnError, "on_error"},
    {ColorRole::ErrorContainer, "error_container"},
    {ColorRole::OnErrorContainer, "on_error_container"},
    {ColorRole::Surface, "surface"},
    {ColorRole::OnSurface, "on_surface"},
    {ColorRole::OnSurfaceVariant, "on_surface_variant"},
    {ColorRole::SurfaceContainerLow, "surface_container_low"},
    {ColorRole::SurfaceContainer, "surface_container"},
    {ColorRole::SurfaceContainerHigh, "surface_container_high"},
    {ColorRole::SurfaceContainerHighest, "surface_container_highest"},
    {ColorRole::OutlineVariant, "outline_variant"},
    {ColorRole::Shadow, "shadow"},
    {ColorRole::Scrim, "scrim"},
}};

constexpr Color clearColor() noexcept { return rgba(0.0F, 0.0F, 0.0F, 0.0F); }

struct ColorSpec {
  std::optional<ColorRole> role;
  Color fixed = clearColor();
  float alpha = 1.0F;
  // Resolve the mix with the base so either role follows live theme changes.
  ColorRole tint = ColorRole::OnSurface;
  float tintAmount = 0.0F;

  bool operator==(const ColorSpec&) const = default;
};

enum class Interaction { Rest, Hover, Press };

constexpr Interaction interaction(bool highlighted, bool pressed) noexcept {
  return pressed ? Interaction::Press : highlighted ? Interaction::Hover : Interaction::Rest;
}

// Transparent layers can also follow a widget's custom foreground.
ColorSpec interactionOverlay(ColorSpec ink, Interaction state) noexcept;
ColorSpec interactionFill(ColorSpec rest, Interaction state, ColorRole ink = ColorRole::OnSurface) noexcept;
ColorSpec selectionFill(Interaction state = Interaction::Rest) noexcept;
// Fades toward Surface by mixing, so content behind a disabled control does not show through. Clear stays clear.
ColorSpec disabledColor(ColorSpec rest, float strength) noexcept;

constexpr ColorSpec clearColorSpec() noexcept {
  return ColorSpec{.role = std::nullopt, .fixed = clearColor(), .alpha = 1.0F};
}

// Multiplies a spec's alpha, keeping any color role intact so theme switches still resolve.
// Distinct from withAlpha(Color, float) in render/core/color.h, which replaces the alpha of an
// already-resolved color and therefore cannot preserve the role.
constexpr ColorSpec scaleAlpha(const ColorSpec& color, float factor) noexcept {
  ColorSpec out = color;
  out.alpha = std::clamp(out.alpha * std::clamp(factor, 0.0F, 1.0F), 0.0F, 1.0F);
  return out;
}

// Runtime UI palette: one color per ColorRole, resolved from the generated theme tokens.
struct Palette {
  Color primary;
  Color onPrimary;
  Color primaryContainer;
  Color onPrimaryContainer;
  Color secondary;
  Color onSecondary;
  Color secondaryContainer;
  Color onSecondaryContainer;
  Color tertiary;
  Color onTertiary;
  Color tertiaryContainer;
  Color onTertiaryContainer;
  Color error;
  Color onError;
  Color errorContainer;
  Color onErrorContainer;
  Color surface;
  Color onSurface;
  Color onSurfaceVariant;
  Color surfaceContainerLow;
  Color surfaceContainer;
  Color surfaceContainerHigh;
  Color surfaceContainerHighest;
  Color outlineVariant;
  Color shadow;
  Color scrim;

  bool operator==(const Palette&) const = default;
};

extern Palette palette;

namespace ui {
  Palette defaultDarkPalette();
}

const Color& colorForRole(const Palette& colors, ColorRole role) noexcept;
Color& colorForRole(Palette& colors, ColorRole role) noexcept;
const Color& colorForRole(ColorRole role) noexcept;
Color colorForRole(ColorRole role, float alpha) noexcept;
std::optional<ColorRole> colorRoleFromToken(std::string_view token);
std::string_view colorRoleToken(ColorRole role) noexcept;
ColorSpec colorSpecFromRole(ColorRole role, float alpha = 1.0F) noexcept;
ColorSpec fixedColorSpec(const Color& color) noexcept;
Color resolveColorSpec(const ColorSpec& color) noexcept;
bool isLightPalette() noexcept;
// Set by ThemeService from resolved light/dark mode (not inferred from palette colors).
bool isResolvedLightTheme() noexcept;
void setResolvedThemeLight(bool light) noexcept;

void setPalette(const Palette& p);

// Safe to read from worker threads.
Color colorForRoleSnapshot(ColorRole role);

inline ColorSpec scrollbarTrackColor() noexcept {
  return disabledColor(colorSpecFromRole(ColorRole::OutlineVariant), Style::disabledOutlineAlpha);
}
inline ColorSpec scrollbarThumbColor() noexcept {
  return disabledColor(colorSpecFromRole(ColorRole::OnSurfaceVariant), 0.5F);
}
inline ColorSpec focusRingColorSpec() noexcept { return colorSpecFromRole(ColorRole::Secondary); }

// Fired after setPalette() writes. Controls subscribe in their constructor
// and re-apply palette-derived colors to their scene nodes on each emit.
Signal<>& paletteChanged();

// Linearly interpolates each field of two palettes in sRGB space. Used by
// ThemeService to drive smooth cross-fade transitions on theme changes.
Palette lerpPalette(const Palette& a, const Palette& b, float t);

// The stylesheet for icon themes that follow the color scheme (index.theme FollowsColorScheme), as KDE's KIconColors
// writes it: the ColorScheme-* classes use the palette roles corresponding to KDE's Window colors, so
// icons match KDE apps. Declarations are `!important` so a librsvg user stylesheet wins over the icon's own <style>.
std::string iconColorSchemeStylesheet(const Palette& colors);
