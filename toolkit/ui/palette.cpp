#include "ui/palette.h"

#include "render/core/color.h"
#include "util/string_utils.h"

#include <array>
#include <format>
#include <mutex>
#include <string>
#include <utility>

// Apps install their palette with setPalette() before building UI.
Palette palette{};
bool g_resolvedThemeLight = false;

namespace {

  constexpr float interactionStrength(Interaction state) {
    return state == Interaction::Press ? 0.16F : state == Interaction::Hover ? 0.10F : 0.0F;
  }

  // Serializes setPalette() writes against colorForRoleSnapshot() reads from the
  // script runtime thread. All other palette reads (colorForRole, rendering) stay
  // on the main thread, so this holds only while setPalette() is main-thread-only.
  std::mutex g_paletteMutex;

  std::string normalizedRoleToken(std::string_view token) {
    std::string normalized = StringUtils::trim(token);
    StringUtils::toLowerInPlace(normalized);
    return normalized;
  }

} // namespace

const Color& colorForRole(const Palette& colors, ColorRole role) noexcept {
  switch (role) {
  case ColorRole::Primary:
    return colors.primary;
  case ColorRole::OnPrimary:
    return colors.onPrimary;
  case ColorRole::PrimaryContainer:
    return colors.primaryContainer;
  case ColorRole::OnPrimaryContainer:
    return colors.onPrimaryContainer;
  case ColorRole::Secondary:
    return colors.secondary;
  case ColorRole::OnSecondary:
    return colors.onSecondary;
  case ColorRole::SecondaryContainer:
    return colors.secondaryContainer;
  case ColorRole::OnSecondaryContainer:
    return colors.onSecondaryContainer;
  case ColorRole::Tertiary:
    return colors.tertiary;
  case ColorRole::OnTertiary:
    return colors.onTertiary;
  case ColorRole::TertiaryContainer:
    return colors.tertiaryContainer;
  case ColorRole::OnTertiaryContainer:
    return colors.onTertiaryContainer;
  case ColorRole::Error:
    return colors.error;
  case ColorRole::OnError:
    return colors.onError;
  case ColorRole::ErrorContainer:
    return colors.errorContainer;
  case ColorRole::OnErrorContainer:
    return colors.onErrorContainer;
  case ColorRole::Surface:
    return colors.surface;
  case ColorRole::OnSurface:
    return colors.onSurface;
  case ColorRole::OnSurfaceVariant:
    return colors.onSurfaceVariant;
  case ColorRole::SurfaceContainerLow:
    return colors.surfaceContainerLow;
  case ColorRole::SurfaceContainer:
    return colors.surfaceContainer;
  case ColorRole::SurfaceContainerHigh:
    return colors.surfaceContainerHigh;
  case ColorRole::SurfaceContainerHighest:
    return colors.surfaceContainerHighest;
  case ColorRole::OutlineVariant:
    return colors.outlineVariant;
  case ColorRole::Shadow:
    return colors.shadow;
  case ColorRole::Scrim:
    return colors.scrim;
  }

  return colors.onSurface;
}

Color& colorForRole(Palette& colors, ColorRole role) noexcept {
  return const_cast<Color&>(colorForRole(std::as_const(colors), role));
}

const Color& colorForRole(ColorRole role) noexcept { return colorForRole(palette, role); }

Color colorForRole(ColorRole role, float alpha) noexcept {
  Color color = colorForRole(role);
  color.a *= alpha;
  return color;
}

std::optional<ColorRole> colorRoleFromToken(std::string_view token) {
  const std::string normalized = normalizedRoleToken(token);
  for (const auto& option : kColorRoleTokens) {
    if (normalized == option.token) {
      return option.role;
    }
  }
  return std::nullopt;
}

std::string_view colorRoleToken(ColorRole role) noexcept {
  for (const auto& option : kColorRoleTokens) {
    if (option.role == role) {
      return option.token;
    }
  }
  return "on_surface";
}

ColorSpec colorSpecFromRole(ColorRole role, float alpha) noexcept {
  return ColorSpec{.role = role, .fixed = clearColor(), .alpha = alpha};
}

ColorSpec fixedColorSpec(const Color& color) noexcept {
  return ColorSpec{.role = std::nullopt, .fixed = color, .alpha = 1.0F};
}

Color resolveColorSpec(const ColorSpec& color) noexcept {
  Color resolved = color.role.has_value() ? colorForRole(*color.role) : color.fixed;
  if (color.tintAmount > 0.0F) {
    resolved = lerpColor(resolved, colorForRole(color.tint), color.tintAmount);
  }
  resolved.a *= color.alpha;
  return resolved;
}

ColorSpec interactionOverlay(ColorSpec ink, Interaction state) noexcept {
  return scaleAlpha(ink, interactionStrength(state));
}

ColorSpec interactionFill(ColorSpec rest, Interaction state, ColorRole ink) noexcept {
  if (state != Interaction::Rest) {
    rest.tint = ink;
    rest.tintAmount = interactionStrength(state);
  }
  return rest;
}

ColorSpec disabledColor(ColorSpec rest, float strength) noexcept {
  if (rest.role || rest.fixed.a > 0.0F) {
    rest.tint = ColorRole::Surface;
    rest.tintAmount = 1.0F - strength;
  }
  return rest;
}

ColorSpec selectionFill(Interaction state) noexcept {
  auto fill = colorSpecFromRole(ColorRole::Surface);
  fill.tint = ColorRole::Primary;
  fill.tintAmount = state == Interaction::Press ? 0.35F : state == Interaction::Hover ? 0.28F : 0.20F;
  return fill;
}

bool isLightPalette() noexcept { return relativeLuminance(palette.surface) > 0.179F; }

bool isResolvedLightTheme() noexcept { return g_resolvedThemeLight; }

void setResolvedThemeLight(bool light) noexcept { g_resolvedThemeLight = light; }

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

Signal<>& paletteChanged() {
  static Signal<> signal;
  return signal;
}

void setPalette(const Palette& p) {
  {
    std::scoped_lock lock(g_paletteMutex);
    if (palette == p) {
      return;
    }
    palette = p;
  }
  paletteChanged().emit();
}

Color colorForRoleSnapshot(ColorRole role) {
  std::scoped_lock lock(g_paletteMutex);
  return colorForRole(role);
}

Palette lerpPalette(const Palette& a, const Palette& b, float t) {
  return Palette{
      .primary = lerpColor(a.primary, b.primary, t),
      .onPrimary = lerpColor(a.onPrimary, b.onPrimary, t),
      .primaryContainer = lerpColor(a.primaryContainer, b.primaryContainer, t),
      .onPrimaryContainer = lerpColor(a.onPrimaryContainer, b.onPrimaryContainer, t),
      .secondary = lerpColor(a.secondary, b.secondary, t),
      .onSecondary = lerpColor(a.onSecondary, b.onSecondary, t),
      .secondaryContainer = lerpColor(a.secondaryContainer, b.secondaryContainer, t),
      .onSecondaryContainer = lerpColor(a.onSecondaryContainer, b.onSecondaryContainer, t),
      .tertiary = lerpColor(a.tertiary, b.tertiary, t),
      .onTertiary = lerpColor(a.onTertiary, b.onTertiary, t),
      .tertiaryContainer = lerpColor(a.tertiaryContainer, b.tertiaryContainer, t),
      .onTertiaryContainer = lerpColor(a.onTertiaryContainer, b.onTertiaryContainer, t),
      .error = lerpColor(a.error, b.error, t),
      .onError = lerpColor(a.onError, b.onError, t),
      .errorContainer = lerpColor(a.errorContainer, b.errorContainer, t),
      .onErrorContainer = lerpColor(a.onErrorContainer, b.onErrorContainer, t),
      .surface = lerpColor(a.surface, b.surface, t),
      .onSurface = lerpColor(a.onSurface, b.onSurface, t),
      .onSurfaceVariant = lerpColor(a.onSurfaceVariant, b.onSurfaceVariant, t),
      .surfaceContainerLow = lerpColor(a.surfaceContainerLow, b.surfaceContainerLow, t),
      .surfaceContainer = lerpColor(a.surfaceContainer, b.surfaceContainer, t),
      .surfaceContainerHigh = lerpColor(a.surfaceContainerHigh, b.surfaceContainerHigh, t),
      .surfaceContainerHighest = lerpColor(a.surfaceContainerHighest, b.surfaceContainerHighest, t),
      .outlineVariant = lerpColor(a.outlineVariant, b.outlineVariant, t),
      .shadow = lerpColor(a.shadow, b.shadow, t),
      .scrim = lerpColor(a.scrim, b.scrim, t),
  };
}

std::string iconColorSchemeStylesheet(const Palette& colors) {
  const std::array<std::pair<std::string_view, const Color*>, 8> classes{{
      {"Text", &colors.onSurface},
      {"Background", &colors.surfaceContainer},
      {"Highlight", &colors.primary},
      {"HighlightedText", &colors.onPrimary},
      {"PositiveText", &colors.tertiary},
      {"NeutralText", &colors.tertiary},
      {"NegativeText", &colors.error},
      {"Accent", &colors.primary},
  }};
  std::string stylesheet;
  for (const auto& [name, color] : classes) {
    stylesheet += std::format(".ColorScheme-{} {{ color: {} !important; }}\n", name, formatRgbHex(*color));
  }
  return stylesheet;
}
