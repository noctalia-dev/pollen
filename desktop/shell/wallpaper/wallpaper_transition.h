#pragma once

#include "config/config_types.h"
#include "shell/render/wallpaper_types.h"

#include <optional>

struct WallpaperEffect {
  WallpaperTransition type = WallpaperTransition::Fade;
  TransitionParams params;
};

// Picks one of the configured transition effects with random parameters. With synced transitions every output gets the
// same effect until the next beginChange().
class WallpaperEffectPicker {
public:
  void beginChange() { m_shared.reset(); }
  [[nodiscard]] WallpaperEffect pick(const WallpaperConfig& config, float aspectRatio);

private:
  std::optional<WallpaperEffect> m_shared;
};
