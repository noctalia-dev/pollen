#pragma once

#include "pollen-desktop-ipc/enum_option.h"

#include <cstdint>

namespace pollen::desktop::ipc {
  enum class ScreenshotRegionModifier : std::uint8_t {
    None = 0,
    Super = 1,
    Ctrl = 2,
    Alt = 3,
    Shift = 4,
    Space = 5,
  };

  inline constexpr EnumOption<ScreenshotRegionModifier> kScreenshotRegionModifiers[] = {
      {ScreenshotRegionModifier::None, "none", "settings.options.none"},
      {ScreenshotRegionModifier::Super, "super", "settings.options.super"},
      {ScreenshotRegionModifier::Ctrl, "ctrl", "settings.options.ctrl"},
      {ScreenshotRegionModifier::Alt, "alt", "settings.options.alt"},
      {ScreenshotRegionModifier::Shift, "shift", "settings.options.shift"},
      {ScreenshotRegionModifier::Space, "space", "settings.options.space"},
  };
} // namespace pollen::desktop::ipc
