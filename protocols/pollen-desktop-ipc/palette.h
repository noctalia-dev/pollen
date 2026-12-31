#pragma once

#include "client.h"
#include "ui/palette.h"

#include <nlohmann/json.hpp>
#include <optional>

namespace pollen::desktop::ipc {
  inline constexpr auto kPaletteLight = "light";
  inline constexpr auto kPaletteColors = "colors";

  // Desktop supplies every role and its resolved mode, independent of the colors' luminance.
  inline std::optional<Palette> parsePalette(const nlohmann::json& reply) {
    const auto light = reply.find(kPaletteLight);
    const auto colors = reply.find(kPaletteColors);
    if (light == reply.end() || !light->is_boolean() || colors == reply.end() || !colors->is_object()) {
      return std::nullopt;
    }
    Palette p;
    for (const auto& [role, token] : kColorRoleTokens) {
      const auto it = colors->find(token);
      if (it == colors->end()
          || !it->is_string()
          || !tryParseHexColor(it->get_ref<const std::string&>(), colorForRole(p, role))) {
        return std::nullopt;
      }
    }
    return p;
  }

  // Prompts can still use the desktop's rounding when they need their own fallback colors.
  inline bool applyPromptAppearance(std::string_view socket, Deadline deadline) {
    const auto appearance = lockAppearance(socket, deadline);
    Style::setCornerRadiusScale(appearance ? appearance->cornerRadiusScale : 1.F);
    if (auto reply = themePalette(socket, deadline)) {
      if (auto colors = parsePalette(*reply)) {
        setResolvedThemeLight(reply->at(kPaletteLight).get<bool>());
        setPalette(*colors);
        return true;
      }
    }
    return false;
  }

  // The bundled palette has base colors only. Derive the remaining roles without a running Desktop.
  inline Palette loadPalette(const nlohmann::json& data, bool light) {
    const auto& j = data.at(light ? "light" : "dark");
    auto color = [&](ColorRole role) { return hex(j.at(colorRoleToken(role)).get_ref<const std::string&>()); };
    Palette p;
    p.primary = color(ColorRole::Primary);
    p.onPrimary = color(ColorRole::OnPrimary);
    p.secondary = color(ColorRole::Secondary);
    p.onSecondary = color(ColorRole::OnSecondary);
    p.tertiary = color(ColorRole::Tertiary);
    p.onTertiary = color(ColorRole::OnTertiary);
    p.error = color(ColorRole::Error);
    p.onError = color(ColorRole::OnError);
    p.surface = color(ColorRole::Surface);
    p.onSurface = color(ColorRole::OnSurface);
    p.surfaceContainer = color(ColorRole::SurfaceContainer);
    p.onSurfaceVariant = color(ColorRole::OnSurfaceVariant);
    p.outlineVariant = color(ColorRole::OutlineVariant);
    p.shadow = color(ColorRole::Shadow);
    p.surfaceContainerLow = lerpColor(p.surface, p.surfaceContainer, .50F);
    p.surfaceContainerHigh = lerpColor(p.surfaceContainer, p.onSurface, .08F);
    p.surfaceContainerHighest = lerpColor(p.surfaceContainer, p.onSurface, .15F);
    p.primaryContainer = lerpColor(p.surface, p.primary, light ? .11F : .095F);
    p.onPrimaryContainer = light ? p.primary : p.tertiary;
    p.secondaryContainer = lerpColor(p.surface, p.secondary, .16F);
    p.onSecondaryContainer = p.onSurface;
    p.tertiaryContainer = lerpColor(p.surface, p.tertiary, .15F);
    p.onTertiaryContainer = p.onSurface;
    p.errorContainer = lerpColor(p.surface, p.error, .2F);
    p.onErrorContainer = p.onSurface;
    p.scrim = rgba(0, 0, 0, .55F);
    return p;
  }
} // namespace pollen::desktop::ipc
