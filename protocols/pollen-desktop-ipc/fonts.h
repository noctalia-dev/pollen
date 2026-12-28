#pragma once

#include <string>

namespace pollen::desktop::ipc::fonts {
  inline constexpr char system[] = "system_fonts";
  inline constexpr char family[] = "family";
  inline constexpr char monospace[] = "monospace";
  inline constexpr char size[] = "size";

  inline constexpr int minSize = 10;
  inline constexpr int maxSize = 24;
  inline constexpr int defaultSize = 14;

  inline std::string id(const char* key) { return std::string("shell.font.") + key; }
} // namespace pollen::desktop::ipc::fonts
