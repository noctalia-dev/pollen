#pragma once

#include "config/types/enum_option.h"

#include <cstdint>
#include <string>

enum class DesktopIconSize : std::uint8_t { Small, Medium, Large };

constexpr EnumOption<DesktopIconSize> kDesktopIconSizes[] = {
    {DesktopIconSize::Small, "small", "settings.options.small"},
    {DesktopIconSize::Medium, "medium", "settings.options.medium"},
    {DesktopIconSize::Large, "large", "settings.options.large"},
};

struct DesktopIconsConfig {
  bool enabled = false;
  DesktopIconSize size = DesktopIconSize::Medium;
  std::string output;
  bool insertHint = false;
  bool locked = false;

  bool operator==(const DesktopIconsConfig&) const = default;
};
