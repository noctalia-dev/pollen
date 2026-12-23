#include "shell/wallpaper/wallpaper_transition.h"

#include "core/random.h"

#include <cmath>
#include <cstddef>

using Random::randomFloat;

namespace {

  TransitionParams randomizeParams(WallpaperTransition type, float smoothness, float aspectRatio) {
    TransitionParams params;
    params.smoothness = smoothness;
    params.aspectRatio = aspectRatio;

    switch (type) {
    case WallpaperTransition::Wipe:
      params.direction = std::floor(randomFloat(0.0F, 4.0F));
      break;
    case WallpaperTransition::Disc:
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      break;
    case WallpaperTransition::Stripes:
      params.stripeCount = std::round(randomFloat(4.0F, 24.0F));
      params.angle = randomFloat(0.0F, 360.0F);
      break;
    case WallpaperTransition::Zoom:
      break;
    case WallpaperTransition::Honeycomb:
      params.cellSize = randomFloat(0.02F, 0.06F);
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      break;
    case WallpaperTransition::Vortex:
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      break;
    case WallpaperTransition::Pixel:
      params.cellSize = randomFloat(0.02F, 0.05F);
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      break;
    case WallpaperTransition::Diamond:
      params.cellSize = randomFloat(0.0345F, 0.069F);
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      break;
    case WallpaperTransition::Golden:
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      params.angle = randomFloat(0.0F, 360.0F);
      break;
    case WallpaperTransition::Melt:
      params.angle = randomFloat(0.0F, 360.0F);
      break;
    case WallpaperTransition::Crt:
    case WallpaperTransition::Fade:
    default:
      break;
    }

    return params;
  }

} // namespace

WallpaperEffect WallpaperEffectPicker::pick(const WallpaperConfig& config, float aspectRatio) {
  if (config.syncTransitions && m_shared) {
    WallpaperEffect effect = *m_shared;
    effect.params.aspectRatio = aspectRatio;
    return effect;
  }

  const auto& transitions = config.transitions;
  const WallpaperTransition type =
      transitions[static_cast<std::size_t>(std::floor(randomFloat(0.0F, static_cast<float>(transitions.size()))))];
  const WallpaperEffect effect{.type = type, .params = randomizeParams(type, config.edgeSmoothness, aspectRatio)};
  if (config.syncTransitions) {
    m_shared = effect;
  }
  return effect;
}
