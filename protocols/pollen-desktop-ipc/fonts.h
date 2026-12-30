#pragma once

#include "config_keys.h"

#include <string>

namespace pollen::desktop::ipc::fonts {
  inline constexpr char system[] = "system_fonts";
  inline constexpr char family[] = "family";
  inline constexpr char monospace[] = "monospace";
  inline constexpr char size[] = "size";

  // Points at 96 dpi.
  inline constexpr float minSize = 8.0F;
  inline constexpr float maxSize = 18.0F;
  inline constexpr float defaultSize = 10.0F;

  inline std::string id(const char* key) { return std::string(configKey::shell) + "." + configKey::font + "." + key; }
} // namespace pollen::desktop::ipc::fonts
