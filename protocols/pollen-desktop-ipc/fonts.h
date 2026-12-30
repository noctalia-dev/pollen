#pragma once

#include <string>

namespace pollen::desktop::ipc::fonts {
  inline constexpr char system[] = "system_fonts";
  inline constexpr char family[] = "family";
  inline constexpr char monospace[] = "monospace";
  inline constexpr char size[] = "size";

  // Points at 96 dpi.
  inline constexpr float minSize = 7.5F;
  inline constexpr float maxSize = 18.0F;
  inline constexpr float defaultSize = 11.0F;

  inline std::string id(const char* key) { return std::string("shell.font.") + key; }
} // namespace pollen::desktop::ipc::fonts
