#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

enum class TrayIconType : std::uint8_t { Default, Desktop, Symbolic };

struct StatusIconRequest {
  std::string_view name;
  std::string_view themePath;
  std::span<const std::string> appHints;
  TrayIconType type = TrayIconType::Default;
  bool hasPixmap = false;
};

namespace status_icons {
  bool looksGenericStatusItemName(std::string_view value);
  std::vector<std::string> identifierVariants(std::string_view value);
} // namespace status_icons
