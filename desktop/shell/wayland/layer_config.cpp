#include "shell/wayland/layer_config.h"

#include "core/log.h"

LayerMaterial shell::sharedMaterial(const ShellConfig::MaterialConfig& config) {
  LayerMaterial material{};
  material.tint = materialColor(colorForRole(ColorRole::Surface, config.backgroundOpacity));
  material.border = materialColor(resolveColorSpec(config.outline));
  material.borderWidth = config.outlineWidth;
  material.shadow = config.shadow ? 1.0F : 0.0F;
  material.blur = config.compositorBlur;
  return material;
}

LayerShellLayer layerShellLayerFromConfig(std::string_view layer) {
  if (layer == "overlay") {
    return LayerShellLayer::Overlay;
  }
  if (layer == "top") {
    return LayerShellLayer::Top;
  }
  logWarn("wayland", "invalid layer-shell layer '{}'; expected top or overlay", layer);
  return LayerShellLayer::Top;
}
