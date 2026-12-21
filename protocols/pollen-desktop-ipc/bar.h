#pragma once

#include <string_view>

namespace pollen::desktop::ipc {
  inline constexpr std::string_view kCapsuleGroupTokenPrefix = "group:";
  inline constexpr std::string_view kAutoHide = "auto_hide";
  inline constexpr std::string_view kSmartAutoHide = "smart_auto_hide";
  inline constexpr std::string_view kFitContent = "fit_content";
} // namespace pollen::desktop::ipc
