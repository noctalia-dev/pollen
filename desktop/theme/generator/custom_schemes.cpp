// Custom (non-M3) schemes: vibrant, faithful, soft, dysfunctional, muted.
//
// These do NOT use TonalPalette. Pipeline:
//   downsample → k-means in Lab space (deterministic init by sort-by-L) →
//   scheme-specific scoring to pick primary/secondary/tertiary seeds →
//   generate the built-in token map in HSL space using shiftHue/adjustSurface/
//   ensureContrast helpers from theme/color.h + theme/contrast.h.

#include "theme/fixed_palette.h"
#include "theme/generator/color.h"
#include "theme/generator/contrast.h"
#include "theme/generator/custom/palette_extractor.h"
#include "theme/generator/palette_generator.h"
#include "theme/palette.h"
#include "theme/scheme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace pollen::desktop::theme {

  namespace {

    // ────────────────────────────────────────────────────────────────────────────
    // find_error_color
    // ────────────────────────────────────────────────────────────────────────────

    Color findErrorColor(const std::vector<Color>& palette) {
      for (const auto& c : palette) {
        auto [h, s, l] = c.toHsl();
        if ((h <= 30.0 || h >= 330.0) && s > 0.4 && l > 0.3 && l < 0.7) {
          return c;
        }
      }
      return Color::fromHex("#FD4663");
    }

    struct SelectedColors {
      Color primary;
      double primaryH = 0.0;
      double primaryS = 0.0;
      Color secondary;
      Color tertiary;
      Color error;
    };

    SelectedColors selectHueSeparatedColors(const std::vector<Color>& palette, const Color& fallbackPrimary) {
      const Color primary = palette.empty() ? fallbackPrimary : palette[0];
      const auto [primaryH, primaryS, _pl] = primary.toHsl();
      (void)_pl;

      constexpr double kMinHueDistance = 30.0;
      Color secondary = shiftHue(primary, 30.0);
      if (palette.size() > 1) {
        const auto [sh, _ss, _sl] = palette[1].toHsl();
        (void)_ss;
        (void)_sl;
        if (hueDistance(primaryH, sh) > kMinHueDistance) {
          secondary = palette[1];
        }
      }
      Color tertiary = shiftHue(primary, 60.0);
      if (palette.size() > 2) {
        const auto [th, _ts, _tl] = palette[2].toHsl();
        const auto [sh, _ss, _sl] = secondary.toHsl();
        (void)_ts;
        (void)_tl;
        (void)_ss;
        (void)_sl;
        if (hueDistance(primaryH, th) > kMinHueDistance && hueDistance(sh, th) > kMinHueDistance) {
          tertiary = palette[2];
        }
      }
      return SelectedColors{
          .primary = primary,
          .primaryH = primaryH,
          .primaryS = primaryS,
          .secondary = secondary,
          .tertiary = tertiary,
          .error = findErrorColor(palette),
      };
    }

    // ────────────────────────────────────────────────────────────────────────────
    // HSL-space token map generators (vibrant / faithful / soft / dysfunctional).
    // ────────────────────────────────────────────────────────────────────────────

    using TokenMap = std::unordered_map<std::string, uint32_t>;

    TokenMap assembleTokenMap(
        const Color& primary, const Color& onPrimary, const Color& primaryContainer, const Color& onPrimaryContainer,
        const Color& primaryFixed, const Color& primaryFixedDim, const Color& onPrimaryFixed,
        const Color& onPrimaryFixedVariant, const Color& secondary, const Color& onSecondary,
        const Color& secondaryContainer, const Color& onSecondaryContainer, const Color& secondaryFixed,
        const Color& secondaryFixedDim, const Color& onSecondaryFixed, const Color& onSecondaryFixedVariant,
        const Color& tertiary, const Color& onTertiary, const Color& tertiaryContainer,
        const Color& onTertiaryContainer, const Color& tertiaryFixed, const Color& tertiaryFixedDim,
        const Color& onTertiaryFixed, const Color& onTertiaryFixedVariant, const Color& error, const Color& onError,
        const Color& errorContainer, const Color& onErrorContainer, const Color& background, const Color& onBackground,
        const Color& surface, const Color& onSurface, const Color& surfaceVariant, const Color& onSurfaceVariant,
        const Color& surfaceDim, const Color& surfaceBright, const Color& surfaceContainerLowest,
        const Color& surfaceContainerLow, const Color& surfaceContainer, const Color& surfaceContainerHigh,
        const Color& surfaceContainerHighest, const Color& outline, const Color& outlineVariant,
        const Color& inverseSurface, const Color& inverseOnSurface, const Color& inversePrimary, const Color& scrim
    ) {
      return {
          {"primary", primary.toArgb()},
          {"on_primary", onPrimary.toArgb()},
          {"primary_container", primaryContainer.toArgb()},
          {"on_primary_container", onPrimaryContainer.toArgb()},
          {"primary_fixed", primaryFixed.toArgb()},
          {"primary_fixed_dim", primaryFixedDim.toArgb()},
          {"on_primary_fixed", onPrimaryFixed.toArgb()},
          {"on_primary_fixed_variant", onPrimaryFixedVariant.toArgb()},
          {"surface_tint", primary.toArgb()},
          {"secondary", secondary.toArgb()},
          {"on_secondary", onSecondary.toArgb()},
          {"secondary_container", secondaryContainer.toArgb()},
          {"on_secondary_container", onSecondaryContainer.toArgb()},
          {"secondary_fixed", secondaryFixed.toArgb()},
          {"secondary_fixed_dim", secondaryFixedDim.toArgb()},
          {"on_secondary_fixed", onSecondaryFixed.toArgb()},
          {"on_secondary_fixed_variant", onSecondaryFixedVariant.toArgb()},
          {"tertiary", tertiary.toArgb()},
          {"on_tertiary", onTertiary.toArgb()},
          {"tertiary_container", tertiaryContainer.toArgb()},
          {"on_tertiary_container", onTertiaryContainer.toArgb()},
          {"tertiary_fixed", tertiaryFixed.toArgb()},
          {"tertiary_fixed_dim", tertiaryFixedDim.toArgb()},
          {"on_tertiary_fixed", onTertiaryFixed.toArgb()},
          {"on_tertiary_fixed_variant", onTertiaryFixedVariant.toArgb()},
          {"error", error.toArgb()},
          {"on_error", onError.toArgb()},
          {"error_container", errorContainer.toArgb()},
          {"on_error_container", onErrorContainer.toArgb()},
          {"background", background.toArgb()},
          {"on_background", onBackground.toArgb()},
          {"surface", surface.toArgb()},
          {"on_surface", onSurface.toArgb()},
          {"surface_variant", surfaceVariant.toArgb()},
          {"on_surface_variant", onSurfaceVariant.toArgb()},
          {"surface_dim", surfaceDim.toArgb()},
          {"surface_bright", surfaceBright.toArgb()},
          {"surface_container_lowest", surfaceContainerLowest.toArgb()},
          {"surface_container_low", surfaceContainerLow.toArgb()},
          {"surface_container", surfaceContainer.toArgb()},
          {"surface_container_high", surfaceContainerHigh.toArgb()},
          {"surface_container_highest", surfaceContainerHighest.toArgb()},
          {"outline", outline.toArgb()},
          {"outline_variant", outlineVariant.toArgb()},
          {"inverse_surface", inverseSurface.toArgb()},
          {"inverse_on_surface", inverseOnSurface.toArgb()},
          {"inverse_primary", inversePrimary.toArgb()},
          {"shadow", Color(0, 0, 0).toArgb()},
          {"scrim", scrim.toArgb()},
      };
    }

    TokenMap generateNormalDark(const std::vector<Color>& palette) {
      const auto [primary, primary_h, primary_s, secondary, tertiary, error] =
          selectHueSeparatedColors(palette, Color(255, 245, 155));

      auto [ph, ps, pl] = primary.toHsl();
      const Color primary_adjusted = Color::fromHsl(ph, std::max(ps, 0.7), std::max(pl, 0.65));
      auto [sh2, ss2, sl2] = secondary.toHsl();
      const Color secondary_adjusted = Color::fromHsl(sh2, std::max(ss2, 0.6), std::max(sl2, 0.60));
      auto [th2, ts2, tl2] = tertiary.toHsl();
      const Color tertiary_adjusted = Color::fromHsl(th2, std::max(ts2, 0.5), std::max(tl2, 0.60));

      auto makeContainerDark = [](const Color& base) {
        auto [h, s, l] = base.toHsl();
        // Scale the saturation step by the remaining headroom instead of adding a
        // constant: a flat +0.15 clamps at S = 1.0 for already-saturated accents,
        // producing a maximally saturated "container" instead of a muted one.
        return Color::fromHsl(h, s + 0.15 * (1.0 - s), std::max(l - 0.35, 0.15));
      };
      const Color primary_container = makeContainerDark(primary_adjusted);
      const Color secondary_container = makeContainerDark(secondary_adjusted);
      const Color tertiary_container = makeContainerDark(tertiary_adjusted);
      const Color error_container = makeContainerDark(error);

      // Surface heuristic — shift cyan toward blue, cap saturation by hue band.
      auto [surface_hue_tmp, ssurf, _ignored] = palette[0].toHsl();
      (void)_ignored;
      double surface_hue = surface_hue_tmp;
      if (surface_hue >= 160.0 && surface_hue <= 200.0) {
        surface_hue = std::fmod(surface_hue + 10.0, 360.0);
      }
      double surface_sat_cap;
      if (surface_hue < 60.0 || surface_hue > 300.0) {
        surface_sat_cap = 0.35;
      } else if (surface_hue < 120.0) {
        surface_sat_cap = 0.50;
      } else {
        surface_sat_cap = 0.90;
      }

      const Color base_surface = Color::fromHsl(surface_hue, std::min(ssurf, surface_sat_cap), 0.5);
      const Color surface = adjustSurface(base_surface, surface_sat_cap, 0.12);
      const Color surface_variant = adjustSurface(base_surface, std::min(0.80, surface_sat_cap), 0.16);

      const Color surface_container_lowest = adjustSurface(base_surface, 0.85, 0.06);
      // Containers step away from surface (0.12) in order, like Material 3's tonal ladder.
      const Color surface_container_low = adjustSurface(base_surface, 0.85, 0.14);
      const Color surface_container = adjustSurface(base_surface, 0.70, 0.16);
      const Color surface_container_high = adjustSurface(base_surface, 0.75, 0.20);
      const Color surface_container_highest = adjustSurface(base_surface, 0.70, 0.24);

      auto [text_h, _tsh, _tsl] = palette[0].toHsl();
      (void)_tsh;
      (void)_tsl;
      const Color base_on_surface = Color::fromHsl(text_h, 0.05, 0.95);
      const Color on_surface = ensureContrast(base_on_surface, surface, 4.5);
      const Color base_on_surface_variant = Color::fromHsl(text_h, 0.05, 0.70);
      const Color on_surface_variant = ensureContrast(base_on_surface_variant, surface_variant, 4.5);

      const Color outline = ensureContrast(adjustSurface(palette[0], 0.10, 0.30), surface, 3.0);
      const Color outline_variant = ensureContrast(adjustSurface(palette[0], 0.10, 0.40), surface, 3.0);

      const Color dark_fg = Color::fromHsl(std::get<0>(palette[0].toHsl()), 0.20, 0.12);
      const Color on_primary = ensureContrast(dark_fg, primary_adjusted, 4.5);
      const Color on_secondary = ensureContrast(dark_fg, secondary_adjusted, 4.5);
      const Color on_tertiary = ensureContrast(dark_fg, tertiary_adjusted, 4.5);
      const Color on_error = ensureContrast(dark_fg, error, 4.5);

      const Color on_primary_container =
          ensureContrast(Color::fromHsl(primary_h, primary_s, 0.90), primary_container, 4.5, 1);
      auto [sec_h, sec_s, _sl] = secondary.toHsl();
      (void)_sl;
      const Color on_secondary_container =
          ensureContrast(Color::fromHsl(sec_h, sec_s, 0.90), secondary_container, 4.5, 1);
      auto [ter_h, ter_s, _tl] = tertiary.toHsl();
      (void)_tl;
      const Color on_tertiary_container =
          ensureContrast(Color::fromHsl(ter_h, ter_s, 0.90), tertiary_container, 4.5, 1);
      auto [err_h, err_s, _el] = error.toHsl();
      (void)_el;
      const Color on_error_container = ensureContrast(Color::fromHsl(err_h, err_s, 0.90), error_container, 4.5, 1);

      const Color scrim = Color(0, 0, 0);

      const double inv_h = std::get<0>(palette[0].toHsl());
      const Color inverse_surface = Color::fromHsl(inv_h, 0.08, 0.90);
      const Color inverse_on_surface = Color::fromHsl(inv_h, 0.05, 0.15);
      const Color inverse_primary = Color::fromHsl(primary_h, std::max(primary_s * 0.8, 0.5), 0.40);

      const Color background = surface;
      const Color on_background = on_surface;

      auto makeFixedDark = [](const Color& base) {
        auto [h, s, l] = base.toHsl();
        (void)l;
        return std::pair<Color, Color>{
            Color::fromHsl(h, std::max(s, 0.70), 0.85), Color::fromHsl(h, std::max(s, 0.65), 0.75)
        };
      };
      auto [primary_fixed, primary_fixed_dim] = makeFixedDark(primary_adjusted);
      auto [secondary_fixed, secondary_fixed_dim] = makeFixedDark(secondary_adjusted);
      auto [tertiary_fixed, tertiary_fixed_dim] = makeFixedDark(tertiary_adjusted);

      const Color on_primary_fixed = ensureContrast(Color::fromHsl(primary_h, 0.15, 0.15), primary_fixed, 4.5);
      const Color on_primary_fixed_variant =
          ensureContrast(Color::fromHsl(primary_h, 0.15, 0.20), primary_fixed_dim, 4.5);
      const Color on_secondary_fixed = ensureContrast(Color::fromHsl(sec_h, 0.15, 0.15), secondary_fixed, 4.5);
      const Color on_secondary_fixed_variant =
          ensureContrast(Color::fromHsl(sec_h, 0.15, 0.20), secondary_fixed_dim, 4.5);
      const Color on_tertiary_fixed = ensureContrast(Color::fromHsl(ter_h, 0.15, 0.15), tertiary_fixed, 4.5);
      const Color on_tertiary_fixed_variant =
          ensureContrast(Color::fromHsl(ter_h, 0.15, 0.20), tertiary_fixed_dim, 4.5);

      const Color surface_dim = adjustSurface(base_surface, 0.85, 0.08);
      const Color surface_bright = adjustSurface(base_surface, 0.75, 0.24);

      return assembleTokenMap(
          primary_adjusted, on_primary, primary_container, on_primary_container, primary_fixed, primary_fixed_dim,
          on_primary_fixed, on_primary_fixed_variant, secondary_adjusted, on_secondary, secondary_container,
          on_secondary_container, secondary_fixed, secondary_fixed_dim, on_secondary_fixed, on_secondary_fixed_variant,
          tertiary_adjusted, on_tertiary, tertiary_container, on_tertiary_container, tertiary_fixed, tertiary_fixed_dim,
          on_tertiary_fixed, on_tertiary_fixed_variant, error, on_error, error_container, on_error_container,
          background, on_background, surface, on_surface, surface_variant, on_surface_variant, surface_dim,
          surface_bright, surface_container_lowest, surface_container_low, surface_container, surface_container_high,
          surface_container_highest, outline, outline_variant, inverse_surface, inverse_on_surface, inverse_primary,
          scrim
      );
    }

    TokenMap generateNormalLight(const std::vector<Color>& palette) {
      const auto [primary, primary_h, primary_s, secondary, tertiary, error] =
          selectHueSeparatedColors(palette, Color(93, 101, 245));

      auto clamp = [](double v, double lo, double hi) { return std::max(lo, std::min(v, hi)); };

      auto [ph, ps, pl] = primary.toHsl();
      const Color primary_adjusted = Color::fromHsl(ph, std::max(ps, 0.7), clamp(pl, 0.25, 0.45));
      auto [sh2, ss2, sl2] = secondary.toHsl();
      const Color secondary_adjusted = Color::fromHsl(sh2, std::max(ss2, 0.6), clamp(sl2, 0.22, 0.40));
      auto [th2, ts2, tl2] = tertiary.toHsl();
      const Color tertiary_adjusted = Color::fromHsl(th2, std::max(ts2, 0.5), clamp(tl2, 0.20, 0.35));

      auto makeContainerLight = [](const Color& base) {
        auto [h, s, l] = base.toHsl();
        return Color::fromHsl(h, std::max(s - 0.20, 0.30), std::min(l + 0.35, 0.85));
      };
      const Color primary_container = makeContainerLight(primary_adjusted);
      const Color secondary_container = makeContainerLight(secondary_adjusted);
      const Color tertiary_container = makeContainerLight(tertiary_adjusted);
      const Color error_container = makeContainerLight(error);

      const Color surface = adjustSurface(palette[0], 0.90, 0.90);
      const Color surface_variant = adjustSurface(palette[0], 0.80, 0.78);
      const Color surface_container_lowest = adjustSurface(palette[0], 0.85, 0.96);
      // Containers step darker than surface (0.90) in order; only lowest sits above it.
      const Color surface_container_low = adjustSurface(palette[0], 0.85, 0.88);
      const Color surface_container = adjustSurface(palette[0], 0.80, 0.86);
      const Color surface_container_high = adjustSurface(palette[0], 0.75, 0.84);
      const Color surface_container_highest = adjustSurface(palette[0], 0.70, 0.80);

      auto [text_h, surface_s_tmp, _tl3] = palette[0].toHsl();
      const double surface_s = surface_s_tmp;
      (void)_tl3;
      const Color base_on_surface = Color::fromHsl(text_h, 0.05, 0.10);
      const Color on_surface = ensureContrast(base_on_surface, surface, 4.5);
      const Color base_on_surface_variant = Color::fromHsl(text_h, 0.05, 0.35);
      const Color on_surface_variant = ensureContrast(base_on_surface_variant, surface_variant, 4.5);

      const Color light_fg = Color::fromHsl(text_h, 0.1, 0.98);
      const Color on_primary = ensureContrast(light_fg, primary_adjusted, 4.5);
      const Color on_secondary = ensureContrast(light_fg, secondary_adjusted, 4.5);
      const Color on_tertiary = ensureContrast(light_fg, tertiary_adjusted, 4.5);
      const Color on_error = ensureContrast(light_fg, error, 4.5);

      const Color on_primary_container =
          ensureContrast(Color::fromHsl(primary_h, primary_s, 0.15), primary_container, 4.5, -1);
      auto [sec_h, sec_s, _sl] = secondary.toHsl();
      (void)_sl;
      const Color on_secondary_container =
          ensureContrast(Color::fromHsl(sec_h, sec_s, 0.15), secondary_container, 4.5, -1);
      auto [ter_h, ter_s, _tl] = tertiary.toHsl();
      (void)_tl;
      const Color on_tertiary_container =
          ensureContrast(Color::fromHsl(ter_h, ter_s, 0.15), tertiary_container, 4.5, -1);
      auto [err_h, err_s, _el] = error.toHsl();
      (void)_el;
      const Color on_error_container = ensureContrast(Color::fromHsl(err_h, err_s, 0.15), error_container, 4.5, -1);

      auto makeFixedLight = [](const Color& base) {
        auto [h, s, l] = base.toHsl();
        (void)l;
        return std::pair<Color, Color>{
            Color::fromHsl(h, std::max(s, 0.70), 0.40), Color::fromHsl(h, std::max(s, 0.65), 0.30)
        };
      };
      auto [primary_fixed, primary_fixed_dim] = makeFixedLight(primary_adjusted);
      auto [secondary_fixed, secondary_fixed_dim] = makeFixedLight(secondary_adjusted);
      auto [tertiary_fixed, tertiary_fixed_dim] = makeFixedLight(tertiary_adjusted);

      const Color on_primary_fixed = ensureContrast(Color::fromHsl(primary_h, 0.15, 0.90), primary_fixed, 4.5);
      const Color on_primary_fixed_variant =
          ensureContrast(Color::fromHsl(primary_h, 0.15, 0.85), primary_fixed_dim, 4.5);
      const Color on_secondary_fixed = ensureContrast(Color::fromHsl(sec_h, 0.15, 0.90), secondary_fixed, 4.5);
      const Color on_secondary_fixed_variant =
          ensureContrast(Color::fromHsl(sec_h, 0.15, 0.85), secondary_fixed_dim, 4.5);
      const Color on_tertiary_fixed = ensureContrast(Color::fromHsl(ter_h, 0.15, 0.90), tertiary_fixed, 4.5);
      const Color on_tertiary_fixed_variant =
          ensureContrast(Color::fromHsl(ter_h, 0.15, 0.85), tertiary_fixed_dim, 4.5);

      const Color surface_dim = adjustSurface(palette[0], 0.85, 0.82);
      const Color surface_bright = adjustSurface(palette[0], 0.90, 0.95);

      const Color outline = ensureContrast(Color::fromHsl(text_h, std::max(surface_s * 0.4, 0.25), 0.65), surface, 3.0);
      const Color outline_variant =
          ensureContrast(Color::fromHsl(text_h, std::max(surface_s * 0.3, 0.20), 0.75), surface, 3.0);
      const Color scrim = Color(0, 0, 0);

      const Color inverse_surface = Color::fromHsl(text_h, 0.08, 0.15);
      const Color inverse_on_surface = Color::fromHsl(text_h, 0.05, 0.90);
      const Color inverse_primary = Color::fromHsl(primary_h, std::max(primary_s * 0.8, 0.5), 0.70);

      const Color background = surface;
      const Color on_background = on_surface;

      return assembleTokenMap(
          primary_adjusted, on_primary, primary_container, on_primary_container, primary_fixed, primary_fixed_dim,
          on_primary_fixed, on_primary_fixed_variant, secondary_adjusted, on_secondary, secondary_container,
          on_secondary_container, secondary_fixed, secondary_fixed_dim, on_secondary_fixed, on_secondary_fixed_variant,
          tertiary_adjusted, on_tertiary, tertiary_container, on_tertiary_container, tertiary_fixed, tertiary_fixed_dim,
          on_tertiary_fixed, on_tertiary_fixed_variant, error, on_error, error_container, on_error_container,
          background, on_background, surface, on_surface, surface_variant, on_surface_variant, surface_dim,
          surface_bright, surface_container_lowest, surface_container_low, surface_container, surface_container_high,
          surface_container_highest, outline, outline_variant, inverse_surface, inverse_on_surface, inverse_primary,
          scrim
      );
    }

    TokenMap generateSoftDark(const std::vector<Color>& palette) {
      const auto [primary, primary_h, primary_s, secondary, tertiary, error] =
          selectHueSeparatedColors(palette, Color(255, 245, 155));

      auto clamp = [](double v, double lo, double hi) { return std::clamp(v, lo, hi); };

      auto [ph, ps, pl] = primary.toHsl();
      const Color primary_adjusted = Color::fromHsl(ph, clamp(ps, 0.30, 0.55), std::max(pl, 0.65));
      auto [sh2, ss2, sl2] = secondary.toHsl();
      const Color secondary_adjusted = Color::fromHsl(sh2, clamp(ss2, 0.24, 0.45), std::max(sl2, 0.60));
      auto [th2, ts2, tl2] = tertiary.toHsl();
      const Color tertiary_adjusted = Color::fromHsl(th2, clamp(ts2, 0.20, 0.40), std::max(tl2, 0.60));

      auto makeContainerDark = [](const Color& base) {
        auto [h, s, l] = base.toHsl();
        return Color::fromHsl(h, std::min(s + 0.08, 0.60), std::max(l - 0.35, 0.15));
      };
      const Color primary_container = makeContainerDark(primary_adjusted);
      const Color secondary_container = makeContainerDark(secondary_adjusted);
      const Color tertiary_container = makeContainerDark(tertiary_adjusted);
      const Color error_container = makeContainerDark(error);

      const Color base_surface = Color::fromHsl(primary_h, std::min(primary_s, 0.22), 0.5);
      const Color surface = adjustSurface(base_surface, 0.16, 0.12);
      const Color surface_variant = adjustSurface(base_surface, 0.18, 0.16);
      const Color surface_container_lowest = adjustSurface(base_surface, 0.12, 0.06);
      // Containers step away from surface (0.12) in order, like Material 3's tonal ladder.
      const Color surface_container_low = adjustSurface(base_surface, 0.14, 0.14);
      const Color surface_container = adjustSurface(base_surface, 0.16, 0.16);
      const Color surface_container_high = adjustSurface(base_surface, 0.18, 0.20);
      const Color surface_container_highest = adjustSurface(base_surface, 0.20, 0.24);

      const Color base_on_surface = Color::fromHsl(primary_h, 0.04, 0.95);
      const Color on_surface = ensureContrast(base_on_surface, surface, 4.5);
      const Color base_on_surface_variant = Color::fromHsl(primary_h, 0.05, 0.70);
      const Color on_surface_variant = ensureContrast(base_on_surface_variant, surface_variant, 4.5);

      const Color outline = ensureContrast(Color::fromHsl(primary_h, 0.10, 0.30), surface, 3.0);
      const Color outline_variant = ensureContrast(Color::fromHsl(primary_h, 0.12, 0.40), surface, 3.0);

      const Color dark_fg = Color::fromHsl(primary_h, 0.12, 0.12);
      const Color on_primary = ensureContrast(dark_fg, primary_adjusted, 4.5);
      const Color on_secondary = ensureContrast(dark_fg, secondary_adjusted, 4.5);
      const Color on_tertiary = ensureContrast(dark_fg, tertiary_adjusted, 4.5);
      const Color on_error = ensureContrast(dark_fg, error, 4.5);

      const Color on_primary_container =
          ensureContrast(Color::fromHsl(primary_h, 0.20, 0.90), primary_container, 4.5, 1);
      auto [sec_h, sec_s, _sl] = secondary.toHsl();
      (void)_sl;
      const Color on_secondary_container =
          ensureContrast(Color::fromHsl(sec_h, std::min(sec_s, 0.20), 0.90), secondary_container, 4.5, 1);
      auto [ter_h, ter_s, _tl] = tertiary.toHsl();
      (void)_tl;
      const Color on_tertiary_container =
          ensureContrast(Color::fromHsl(ter_h, std::min(ter_s, 0.20), 0.90), tertiary_container, 4.5, 1);
      auto [err_h, err_s, _el] = error.toHsl();
      (void)_el;
      const Color on_error_container =
          ensureContrast(Color::fromHsl(err_h, std::min(err_s, 0.25), 0.90), error_container, 4.5, 1);

      const Color scrim = Color(0, 0, 0);

      const Color inverse_surface = Color::fromHsl(primary_h, 0.05, 0.90);
      const Color inverse_on_surface = Color::fromHsl(primary_h, 0.04, 0.15);
      const Color inverse_primary = Color::fromHsl(primary_h, clamp(primary_s * 0.65, 0.25, 0.45), 0.40);

      const Color background = surface;
      const Color on_background = on_surface;

      auto makeFixedDark = [&](const Color& base) {
        auto [h, s, l] = base.toHsl();
        (void)l;
        return std::pair<Color, Color>{
            Color::fromHsl(h, clamp(s, 0.30, 0.55), 0.85), Color::fromHsl(h, clamp(s, 0.26, 0.48), 0.75)
        };
      };
      auto [primary_fixed, primary_fixed_dim] = makeFixedDark(primary_adjusted);
      auto [secondary_fixed, secondary_fixed_dim] = makeFixedDark(secondary_adjusted);
      auto [tertiary_fixed, tertiary_fixed_dim] = makeFixedDark(tertiary_adjusted);

      const Color on_primary_fixed = ensureContrast(Color::fromHsl(primary_h, 0.10, 0.15), primary_fixed, 4.5);
      const Color on_primary_fixed_variant =
          ensureContrast(Color::fromHsl(primary_h, 0.10, 0.20), primary_fixed_dim, 4.5);
      const Color on_secondary_fixed = ensureContrast(Color::fromHsl(sec_h, 0.10, 0.15), secondary_fixed, 4.5);
      const Color on_secondary_fixed_variant =
          ensureContrast(Color::fromHsl(sec_h, 0.10, 0.20), secondary_fixed_dim, 4.5);
      const Color on_tertiary_fixed = ensureContrast(Color::fromHsl(ter_h, 0.10, 0.15), tertiary_fixed, 4.5);
      const Color on_tertiary_fixed_variant =
          ensureContrast(Color::fromHsl(ter_h, 0.10, 0.20), tertiary_fixed_dim, 4.5);

      const Color surface_dim = adjustSurface(base_surface, 0.14, 0.08);
      const Color surface_bright = adjustSurface(base_surface, 0.20, 0.24);

      return assembleTokenMap(
          primary_adjusted, on_primary, primary_container, on_primary_container, primary_fixed, primary_fixed_dim,
          on_primary_fixed, on_primary_fixed_variant, secondary_adjusted, on_secondary, secondary_container,
          on_secondary_container, secondary_fixed, secondary_fixed_dim, on_secondary_fixed, on_secondary_fixed_variant,
          tertiary_adjusted, on_tertiary, tertiary_container, on_tertiary_container, tertiary_fixed, tertiary_fixed_dim,
          on_tertiary_fixed, on_tertiary_fixed_variant, error, on_error, error_container, on_error_container,
          background, on_background, surface, on_surface, surface_variant, on_surface_variant, surface_dim,
          surface_bright, surface_container_lowest, surface_container_low, surface_container, surface_container_high,
          surface_container_highest, outline, outline_variant, inverse_surface, inverse_on_surface, inverse_primary,
          scrim
      );
    }

    TokenMap generateSoftLight(const std::vector<Color>& palette) {
      const auto [primary, primary_h, primary_s, secondary, tertiary, error] =
          selectHueSeparatedColors(palette, Color(93, 101, 245));

      auto clamp = [](double v, double lo, double hi) { return std::clamp(v, lo, hi); };

      auto [ph, ps, pl] = primary.toHsl();
      const Color primary_adjusted = Color::fromHsl(ph, clamp(ps, 0.30, 0.55), clamp(pl, 0.25, 0.45));
      auto [sh2, ss2, sl2] = secondary.toHsl();
      const Color secondary_adjusted = Color::fromHsl(sh2, clamp(ss2, 0.24, 0.45), clamp(sl2, 0.22, 0.40));
      auto [th2, ts2, tl2] = tertiary.toHsl();
      const Color tertiary_adjusted = Color::fromHsl(th2, clamp(ts2, 0.20, 0.40), clamp(tl2, 0.20, 0.35));

      auto makeContainerLight = [](const Color& base) {
        auto [h, s, l] = base.toHsl();
        return Color::fromHsl(h, std::max(s - 0.10, 0.18), std::min(l + 0.35, 0.85));
      };
      const Color primary_container = makeContainerLight(primary_adjusted);
      const Color secondary_container = makeContainerLight(secondary_adjusted);
      const Color tertiary_container = makeContainerLight(tertiary_adjusted);
      const Color error_container = makeContainerLight(error);

      const Color base_surface = Color::fromHsl(primary_h, std::min(primary_s, 0.22), 0.5);
      const Color surface = adjustSurface(base_surface, 0.16, 0.90);
      const Color surface_variant = adjustSurface(base_surface, 0.18, 0.78);
      const Color surface_container_lowest = adjustSurface(base_surface, 0.12, 0.96);
      // Containers step darker than surface (0.90) in order; only lowest sits above it.
      const Color surface_container_low = adjustSurface(base_surface, 0.14, 0.88);
      const Color surface_container = adjustSurface(base_surface, 0.16, 0.86);
      const Color surface_container_high = adjustSurface(base_surface, 0.18, 0.84);
      const Color surface_container_highest = adjustSurface(base_surface, 0.20, 0.80);

      const Color base_on_surface = Color::fromHsl(primary_h, 0.04, 0.10);
      const Color on_surface = ensureContrast(base_on_surface, surface, 4.5);
      const Color base_on_surface_variant = Color::fromHsl(primary_h, 0.05, 0.35);
      const Color on_surface_variant = ensureContrast(base_on_surface_variant, surface_variant, 4.5);

      const Color light_fg = Color::fromHsl(primary_h, 0.08, 0.98);
      const Color on_primary = ensureContrast(light_fg, primary_adjusted, 4.5);
      const Color on_secondary = ensureContrast(light_fg, secondary_adjusted, 4.5);
      const Color on_tertiary = ensureContrast(light_fg, tertiary_adjusted, 4.5);
      const Color on_error = ensureContrast(light_fg, error, 4.5);

      const Color on_primary_container =
          ensureContrast(Color::fromHsl(primary_h, 0.20, 0.15), primary_container, 4.5, -1);
      auto [sec_h, sec_s, _sl] = secondary.toHsl();
      (void)_sl;
      const Color on_secondary_container =
          ensureContrast(Color::fromHsl(sec_h, std::min(sec_s, 0.20), 0.15), secondary_container, 4.5, -1);
      auto [ter_h, ter_s, _tl] = tertiary.toHsl();
      (void)_tl;
      const Color on_tertiary_container =
          ensureContrast(Color::fromHsl(ter_h, std::min(ter_s, 0.20), 0.15), tertiary_container, 4.5, -1);
      auto [err_h, err_s, _el] = error.toHsl();
      (void)_el;
      const Color on_error_container =
          ensureContrast(Color::fromHsl(err_h, std::min(err_s, 0.25), 0.15), error_container, 4.5, -1);

      auto makeFixedLight = [&](const Color& base) {
        auto [h, s, l] = base.toHsl();
        (void)l;
        return std::pair<Color, Color>{
            Color::fromHsl(h, clamp(s, 0.30, 0.55), 0.40), Color::fromHsl(h, clamp(s, 0.26, 0.48), 0.30)
        };
      };
      auto [primary_fixed, primary_fixed_dim] = makeFixedLight(primary_adjusted);
      auto [secondary_fixed, secondary_fixed_dim] = makeFixedLight(secondary_adjusted);
      auto [tertiary_fixed, tertiary_fixed_dim] = makeFixedLight(tertiary_adjusted);

      const Color on_primary_fixed = ensureContrast(Color::fromHsl(primary_h, 0.10, 0.90), primary_fixed, 4.5);
      const Color on_primary_fixed_variant =
          ensureContrast(Color::fromHsl(primary_h, 0.10, 0.85), primary_fixed_dim, 4.5);
      const Color on_secondary_fixed = ensureContrast(Color::fromHsl(sec_h, 0.10, 0.90), secondary_fixed, 4.5);
      const Color on_secondary_fixed_variant =
          ensureContrast(Color::fromHsl(sec_h, 0.10, 0.85), secondary_fixed_dim, 4.5);
      const Color on_tertiary_fixed = ensureContrast(Color::fromHsl(ter_h, 0.10, 0.90), tertiary_fixed, 4.5);
      const Color on_tertiary_fixed_variant =
          ensureContrast(Color::fromHsl(ter_h, 0.10, 0.85), tertiary_fixed_dim, 4.5);

      const Color surface_dim = adjustSurface(base_surface, 0.14, 0.82);
      const Color surface_bright = adjustSurface(base_surface, 0.20, 0.95);

      const Color outline = ensureContrast(Color::fromHsl(primary_h, 0.12, 0.65), surface, 3.0);
      const Color outline_variant = ensureContrast(Color::fromHsl(primary_h, 0.10, 0.75), surface, 3.0);
      const Color scrim = Color(0, 0, 0);

      const Color inverse_surface = Color::fromHsl(primary_h, 0.05, 0.15);
      const Color inverse_on_surface = Color::fromHsl(primary_h, 0.04, 0.90);
      const Color inverse_primary = Color::fromHsl(primary_h, clamp(primary_s * 0.65, 0.25, 0.45), 0.70);

      const Color background = surface;
      const Color on_background = on_surface;

      return assembleTokenMap(
          primary_adjusted, on_primary, primary_container, on_primary_container, primary_fixed, primary_fixed_dim,
          on_primary_fixed, on_primary_fixed_variant, secondary_adjusted, on_secondary, secondary_container,
          on_secondary_container, secondary_fixed, secondary_fixed_dim, on_secondary_fixed, on_secondary_fixed_variant,
          tertiary_adjusted, on_tertiary, tertiary_container, on_tertiary_container, tertiary_fixed, tertiary_fixed_dim,
          on_tertiary_fixed, on_tertiary_fixed_variant, error, on_error, error_container, on_error_container,
          background, on_background, surface, on_surface, surface_variant, on_surface_variant, surface_dim,
          surface_bright, surface_container_lowest, surface_container_low, surface_container, surface_container_high,
          surface_container_highest, outline, outline_variant, inverse_surface, inverse_on_surface, inverse_primary,
          scrim
      );
    }

    TokenMap generateMutedDark(const std::vector<Color>& palette) {
      const Color primary = palette.empty() ? Color(128, 128, 128) : palette[0];
      auto [primary_h, primary_s, _pl] = primary.toHsl();
      (void)_pl;

      const Color secondary = shiftHue(primary, 15.0);
      const Color tertiary = shiftHue(primary, 30.0);
      const Color error = findErrorColor(palette);

      constexpr double MUTED_SAT_PRIMARY = 0.15;
      constexpr double MUTED_SAT_SECONDARY = 0.12;
      constexpr double MUTED_SAT_TERTIARY = 0.10;
      constexpr double MUTED_SAT_SURFACE = 0.08;

      auto [ph, ps, pl] = primary.toHsl();
      const Color primary_adjusted = Color::fromHsl(ph, std::min(ps, MUTED_SAT_PRIMARY), std::max(pl, 0.65));
      auto [sh2, ss2, sl2] = secondary.toHsl();
      const Color secondary_adjusted = Color::fromHsl(sh2, std::min(ss2, MUTED_SAT_SECONDARY), std::max(sl2, 0.60));
      auto [th2, ts2, tl2] = tertiary.toHsl();
      const Color tertiary_adjusted = Color::fromHsl(th2, std::min(ts2, MUTED_SAT_TERTIARY), std::max(tl2, 0.60));

      auto makeContainerDark = [&](const Color& base) {
        auto [h, s, l] = base.toHsl();
        return Color::fromHsl(h, std::min(s + 0.05, MUTED_SAT_PRIMARY), std::max(l - 0.35, 0.15));
      };
      const Color primary_container = makeContainerDark(primary_adjusted);
      const Color secondary_container = makeContainerDark(secondary_adjusted);
      const Color tertiary_container = makeContainerDark(tertiary_adjusted);
      const Color error_container = makeContainerDark(error);

      const Color base_surface = Color::fromHsl(primary_h, MUTED_SAT_SURFACE, 0.5);
      const Color surface = adjustSurface(base_surface, MUTED_SAT_SURFACE, 0.12);
      const Color surface_variant = adjustSurface(base_surface, MUTED_SAT_SURFACE, 0.16);
      const Color surface_container_lowest = adjustSurface(base_surface, MUTED_SAT_SURFACE, 0.06);
      // Containers step away from surface (0.12) in order, like Material 3's tonal ladder.
      const Color surface_container_low = adjustSurface(base_surface, MUTED_SAT_SURFACE, 0.14);
      const Color surface_container = adjustSurface(base_surface, MUTED_SAT_SURFACE, 0.16);
      const Color surface_container_high = adjustSurface(base_surface, MUTED_SAT_SURFACE, 0.20);
      const Color surface_container_highest = adjustSurface(base_surface, MUTED_SAT_SURFACE, 0.24);

      const Color base_on_surface = Color::fromHsl(primary_h, 0.03, 0.95);
      const Color on_surface = ensureContrast(base_on_surface, surface, 4.5);
      const Color base_on_surface_variant = Color::fromHsl(primary_h, 0.03, 0.70);
      const Color on_surface_variant = ensureContrast(base_on_surface_variant, surface_variant, 4.5);

      const Color outline = ensureContrast(Color::fromHsl(primary_h, 0.05, 0.30), surface, 3.0);
      const Color outline_variant = ensureContrast(Color::fromHsl(primary_h, 0.05, 0.40), surface, 3.0);

      const Color dark_fg = Color::fromHsl(primary_h, 0.10, 0.12);
      const Color on_primary = ensureContrast(dark_fg, primary_adjusted, 4.5);
      const Color on_secondary = ensureContrast(dark_fg, secondary_adjusted, 4.5);
      const Color on_tertiary = ensureContrast(dark_fg, tertiary_adjusted, 4.5);
      const Color on_error = ensureContrast(dark_fg, error, 4.5);

      const Color on_primary_container =
          ensureContrast(Color::fromHsl(primary_h, 0.05, 0.90), primary_container, 4.5, 1);
      auto [sec_h, _ss, _sl] = secondary.toHsl();
      (void)_ss;
      (void)_sl;
      const Color on_secondary_container =
          ensureContrast(Color::fromHsl(sec_h, 0.05, 0.90), secondary_container, 4.5, 1);
      auto [ter_h, _ts, _tl] = tertiary.toHsl();
      (void)_ts;
      (void)_tl;
      const Color on_tertiary_container = ensureContrast(Color::fromHsl(ter_h, 0.05, 0.90), tertiary_container, 4.5, 1);
      auto [err_h, _es, _el] = error.toHsl();
      (void)_es;
      (void)_el;
      const Color on_error_container = ensureContrast(Color::fromHsl(err_h, 0.05, 0.90), error_container, 4.5, 1);

      const Color scrim = Color(0, 0, 0);

      const Color inverse_surface = Color::fromHsl(primary_h, 0.05, 0.90);
      const Color inverse_on_surface = Color::fromHsl(primary_h, 0.03, 0.15);
      const Color inverse_primary = Color::fromHsl(primary_h, std::min(primary_s * 0.5, MUTED_SAT_PRIMARY), 0.40);

      const Color background = surface;
      const Color on_background = on_surface;

      auto makeFixedDark = [&](const Color& base) {
        auto [h, s, l] = base.toHsl();
        (void)l;
        return std::pair<Color, Color>{
            Color::fromHsl(h, std::min(s, MUTED_SAT_PRIMARY), 0.85),
            Color::fromHsl(h, std::min(s, MUTED_SAT_PRIMARY), 0.75)
        };
      };
      auto [primary_fixed, primary_fixed_dim] = makeFixedDark(primary_adjusted);
      auto [secondary_fixed, secondary_fixed_dim] = makeFixedDark(secondary_adjusted);
      auto [tertiary_fixed, tertiary_fixed_dim] = makeFixedDark(tertiary_adjusted);

      const Color on_primary_fixed = ensureContrast(Color::fromHsl(primary_h, 0.05, 0.15), primary_fixed, 4.5);
      const Color on_primary_fixed_variant =
          ensureContrast(Color::fromHsl(primary_h, 0.05, 0.20), primary_fixed_dim, 4.5);
      const Color on_secondary_fixed = ensureContrast(Color::fromHsl(sec_h, 0.05, 0.15), secondary_fixed, 4.5);
      const Color on_secondary_fixed_variant =
          ensureContrast(Color::fromHsl(sec_h, 0.05, 0.20), secondary_fixed_dim, 4.5);
      const Color on_tertiary_fixed = ensureContrast(Color::fromHsl(ter_h, 0.05, 0.15), tertiary_fixed, 4.5);
      const Color on_tertiary_fixed_variant =
          ensureContrast(Color::fromHsl(ter_h, 0.05, 0.20), tertiary_fixed_dim, 4.5);

      const Color surface_dim = adjustSurface(base_surface, MUTED_SAT_SURFACE, 0.08);
      const Color surface_bright = adjustSurface(base_surface, MUTED_SAT_SURFACE, 0.24);

      return assembleTokenMap(
          primary_adjusted, on_primary, primary_container, on_primary_container, primary_fixed, primary_fixed_dim,
          on_primary_fixed, on_primary_fixed_variant, secondary_adjusted, on_secondary, secondary_container,
          on_secondary_container, secondary_fixed, secondary_fixed_dim, on_secondary_fixed, on_secondary_fixed_variant,
          tertiary_adjusted, on_tertiary, tertiary_container, on_tertiary_container, tertiary_fixed, tertiary_fixed_dim,
          on_tertiary_fixed, on_tertiary_fixed_variant, error, on_error, error_container, on_error_container,
          background, on_background, surface, on_surface, surface_variant, on_surface_variant, surface_dim,
          surface_bright, surface_container_lowest, surface_container_low, surface_container, surface_container_high,
          surface_container_highest, outline, outline_variant, inverse_surface, inverse_on_surface, inverse_primary,
          scrim
      );
    }

    TokenMap generateMutedLight(const std::vector<Color>& palette) {
      const Color primary = palette.empty() ? Color(128, 128, 128) : palette[0];
      auto [primary_h, primary_s, _pl] = primary.toHsl();
      (void)_pl;

      const Color secondary = shiftHue(primary, 15.0);
      const Color tertiary = shiftHue(primary, 30.0);
      const Color error = findErrorColor(palette);

      constexpr double MUTED_SAT_PRIMARY = 0.15;
      constexpr double MUTED_SAT_SECONDARY = 0.12;
      constexpr double MUTED_SAT_TERTIARY = 0.10;
      constexpr double MUTED_SAT_SURFACE = 0.08;

      auto [ph, ps, pl] = primary.toHsl();
      const Color primary_adjusted = Color::fromHsl(ph, std::min(ps, MUTED_SAT_PRIMARY), std::min(pl, 0.45));
      auto [sh2, ss2, sl2] = secondary.toHsl();
      const Color secondary_adjusted = Color::fromHsl(sh2, std::min(ss2, MUTED_SAT_SECONDARY), std::min(sl2, 0.40));
      auto [th2, ts2, tl2] = tertiary.toHsl();
      const Color tertiary_adjusted = Color::fromHsl(th2, std::min(ts2, MUTED_SAT_TERTIARY), std::min(tl2, 0.35));

      auto makeContainerLight = [](const Color& base) {
        auto [h, s, l] = base.toHsl();
        return Color::fromHsl(h, std::max(s - 0.05, 0.05), std::min(l + 0.35, 0.85));
      };
      const Color primary_container = makeContainerLight(primary_adjusted);
      const Color secondary_container = makeContainerLight(secondary_adjusted);
      const Color tertiary_container = makeContainerLight(tertiary_adjusted);
      const Color error_container = makeContainerLight(error);

      const Color surface = adjustSurface(primary, MUTED_SAT_SURFACE, 0.90);
      const Color surface_variant = adjustSurface(primary, MUTED_SAT_SURFACE, 0.78);
      const Color surface_container_lowest = adjustSurface(primary, MUTED_SAT_SURFACE, 0.96);
      // Containers step darker than surface (0.90) in order; only lowest sits above it.
      const Color surface_container_low = adjustSurface(primary, MUTED_SAT_SURFACE, 0.88);
      const Color surface_container = adjustSurface(primary, MUTED_SAT_SURFACE, 0.86);
      const Color surface_container_high = adjustSurface(primary, MUTED_SAT_SURFACE, 0.84);
      const Color surface_container_highest = adjustSurface(primary, MUTED_SAT_SURFACE, 0.80);

      const Color base_on_surface = Color::fromHsl(primary_h, 0.03, 0.10);
      const Color on_surface = ensureContrast(base_on_surface, surface, 4.5);
      const Color base_on_surface_variant = Color::fromHsl(primary_h, 0.03, 0.35);
      const Color on_surface_variant = ensureContrast(base_on_surface_variant, surface_variant, 4.5);

      const Color light_fg = Color::fromHsl(primary_h, 0.05, 0.98);
      const Color on_primary = ensureContrast(light_fg, primary_adjusted, 4.5);
      const Color on_secondary = ensureContrast(light_fg, secondary_adjusted, 4.5);
      const Color on_tertiary = ensureContrast(light_fg, tertiary_adjusted, 4.5);
      const Color on_error = ensureContrast(light_fg, error, 4.5);

      const Color on_primary_container =
          ensureContrast(Color::fromHsl(primary_h, 0.05, 0.15), primary_container, 4.5, -1);
      auto [sec_h, _ss, _sl] = secondary.toHsl();
      (void)_ss;
      (void)_sl;
      const Color on_secondary_container =
          ensureContrast(Color::fromHsl(sec_h, 0.05, 0.15), secondary_container, 4.5, -1);
      auto [ter_h, _ts, _tl] = tertiary.toHsl();
      (void)_ts;
      (void)_tl;
      const Color on_tertiary_container =
          ensureContrast(Color::fromHsl(ter_h, 0.05, 0.15), tertiary_container, 4.5, -1);
      auto [err_h, _es, _el] = error.toHsl();
      (void)_es;
      (void)_el;
      const Color on_error_container = ensureContrast(Color::fromHsl(err_h, 0.05, 0.15), error_container, 4.5, -1);

      auto makeFixedLight = [&](const Color& base) {
        auto [h, s, l] = base.toHsl();
        (void)l;
        (void)s;
        return std::pair<Color, Color>{
            Color::fromHsl(h, std::min(s, MUTED_SAT_PRIMARY), 0.40),
            Color::fromHsl(h, std::min(s, MUTED_SAT_PRIMARY), 0.30)
        };
      };
      auto [primary_fixed, primary_fixed_dim] = makeFixedLight(primary_adjusted);
      auto [secondary_fixed, secondary_fixed_dim] = makeFixedLight(secondary_adjusted);
      auto [tertiary_fixed, tertiary_fixed_dim] = makeFixedLight(tertiary_adjusted);

      const Color on_primary_fixed = ensureContrast(Color::fromHsl(primary_h, 0.05, 0.90), primary_fixed, 4.5);
      const Color on_primary_fixed_variant =
          ensureContrast(Color::fromHsl(primary_h, 0.05, 0.85), primary_fixed_dim, 4.5);
      const Color on_secondary_fixed = ensureContrast(Color::fromHsl(sec_h, 0.05, 0.90), secondary_fixed, 4.5);
      const Color on_secondary_fixed_variant =
          ensureContrast(Color::fromHsl(sec_h, 0.05, 0.85), secondary_fixed_dim, 4.5);
      const Color on_tertiary_fixed = ensureContrast(Color::fromHsl(ter_h, 0.05, 0.90), tertiary_fixed, 4.5);
      const Color on_tertiary_fixed_variant =
          ensureContrast(Color::fromHsl(ter_h, 0.05, 0.85), tertiary_fixed_dim, 4.5);

      const Color surface_dim = adjustSurface(primary, MUTED_SAT_SURFACE, 0.82);
      const Color surface_bright = adjustSurface(primary, MUTED_SAT_SURFACE, 0.95);

      const Color outline = ensureContrast(Color::fromHsl(primary_h, 0.05, 0.65), surface, 3.0);
      const Color outline_variant = ensureContrast(Color::fromHsl(primary_h, 0.05, 0.75), surface, 3.0);
      const Color scrim = Color(0, 0, 0);

      const Color inverse_surface = Color::fromHsl(primary_h, 0.05, 0.15);
      const Color inverse_on_surface = Color::fromHsl(primary_h, 0.03, 0.90);
      const Color inverse_primary = Color::fromHsl(primary_h, std::min(primary_s * 0.5, MUTED_SAT_PRIMARY), 0.70);

      const Color background = surface;
      const Color on_background = on_surface;

      return assembleTokenMap(
          primary_adjusted, on_primary, primary_container, on_primary_container, primary_fixed, primary_fixed_dim,
          on_primary_fixed, on_primary_fixed_variant, secondary_adjusted, on_secondary, secondary_container,
          on_secondary_container, secondary_fixed, secondary_fixed_dim, on_secondary_fixed, on_secondary_fixed_variant,
          tertiary_adjusted, on_tertiary, tertiary_container, on_tertiary_container, tertiary_fixed, tertiary_fixed_dim,
          on_tertiary_fixed, on_tertiary_fixed_variant, error, on_error, error_container, on_error_container,
          background, on_background, surface, on_surface, surface_variant, on_surface_variant, surface_dim,
          surface_bright, surface_container_lowest, surface_container_low, surface_container, surface_container_high,
          surface_container_highest, outline, outline_variant, inverse_surface, inverse_on_surface, inverse_primary,
          scrim
      );
    }

  } // namespace

  GeneratedPalette generateCustom(const std::vector<uint8_t>& rgb112, Scheme scheme) {
    const auto palette = custom::extractPalette(rgb112, scheme, 5);
    GeneratedPalette out;
    if (scheme == Scheme::Soft) {
      out.dark = generateSoftDark(palette);
      out.light = generateSoftLight(palette);
    } else if (scheme == Scheme::Muted) {
      out.dark = generateMutedDark(palette);
      out.light = generateMutedLight(palette);
    } else {
      out.dark = generateNormalDark(palette);
      out.light = generateNormalLight(palette);
    }
    if (!palette.empty()) {
      out.dark["source_color"] = palette[0].toArgb();
      out.light["source_color"] = palette[0].toArgb();
    }
    setGeneratedHoverTokens(out);
    synthesizeTerminalPaletteTokens(out);
    return out;
  }

} // namespace pollen::desktop::theme
