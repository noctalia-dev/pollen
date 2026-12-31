#pragma once

#include "config/config_types.h"
#include "wayland/layer_surface.h"

#include <string_view>

namespace shell {
  LayerMaterial sharedMaterial(const ShellConfig::MaterialConfig& config);
}

LayerShellLayer layerShellLayerFromConfig(std::string_view layer);
