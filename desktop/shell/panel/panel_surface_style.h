#pragma once

#include "config/config_service.h"
#include "config/config_types.h"
#include "render/scene/node.h"
#include "shell/panel/attached_panel_context.h"
#include "shell/wayland/layer_surface.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>

namespace shell::panel_surface {

  inline float contentScale(const ConfigService* configService) noexcept {
    if (configService == nullptr) {
      return 1.0F;
    }
    return std::max(0.1F, configService->config().accessibility.uiScale);
  }

  inline float backgroundOpacity(const ConfigService* configService) noexcept {
    const auto mode =
        configService != nullptr ? configService->config().shell.panel.transparencyMode : PanelTransparencyMode::Solid;
    return detachedPanelBackgroundOpacityForTransparencyMode(mode);
  }

  inline ColorSpec borderColor(const ConfigService* configService, float panelBackgroundOpacity) noexcept {
    const ColorSpec spec = configService != nullptr ? configService->config().shell.panel.borderColor
                                                    : colorSpecFromRole(ColorRole::OutlineVariant);
    return scaleAlpha(spec, panelBackgroundOpacity);
  }

  inline float borderWidth(const ConfigService* configService) noexcept {
    if (configService == nullptr) {
      return Style::borderWidth;
    }
    return std::max(0.0F, configService->config().shell.panel.borderWidth);
  }

  inline void setMaterial(
      LayerSurface& surface, const ConfigService& config, float opacity, float scale, const LayoutRect& card,
      float progress = 1.0F
  ) {
    const auto& style = config.config().shell;
    surface.setMaterial(
        {.edge = static_cast<int>(AttachedRevealDirection::Down),
         .x = card.x,
         .y = card.y,
         .width = card.width,
         .height = card.height,
         .radii = Style::scaledRadiusXl(scale),
         .tint = materialColor(colorForRole(ColorRole::Surface, opacity)),
         .border = materialColor(resolveColorSpec(borderColor(&config, opacity))),
         .borderWidth = style.panel.borders ? borderWidth(&config) : 0.0F,
         .shadow = style.panel.shadow ? 1.0F : 0.0F,
         .blur = true,
         .detached = true,
         .opacity = progress}
    );
  }

  inline float cardOpacity(const ConfigService* configService, float panelBackgroundOpacity) noexcept {
    const auto mode =
        configService != nullptr ? configService->config().shell.panel.transparencyMode : PanelTransparencyMode::Solid;
    return panelCardOpacityForTransparencyMode(mode, panelBackgroundOpacity);
  }

} // namespace shell::panel_surface
