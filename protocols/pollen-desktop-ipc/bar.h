#pragma once

#include <string_view>

namespace pollen::desktop::ipc {
  inline constexpr std::string_view kCapsuleGroupTokenPrefix = "group:";
  namespace capsule {
    inline constexpr char groups[] = "capsule_group";
    inline constexpr char id[] = "id";
    inline constexpr char members[] = "members";
    inline constexpr char enabled[] = "enabled";
    inline constexpr char fill[] = "fill";
    inline constexpr char border[] = "border";
    inline constexpr char borderWidth[] = "border_width";
    inline constexpr char foreground[] = "foreground";
    inline constexpr char padding[] = "padding";
    inline constexpr char radius[] = "radius";
    inline constexpr char opacity[] = "opacity";
    inline constexpr char accordion[] = "accordion";
    inline constexpr char direction[] = "accordion_direction";
    inline constexpr char duration[] = "accordion_duration";
    inline constexpr char delay[] = "accordion_delay_ms";
    inline constexpr char spacing[] = "widget_spacing";
    inline constexpr char start[] = "start";
    inline constexpr char end[] = "end";
  } // namespace capsule
  inline constexpr std::string_view kAutoHide = "auto_hide";
  inline constexpr std::string_view kSmartAutoHide = "smart_auto_hide";
  inline constexpr std::string_view kFitContent = "fit_content";
} // namespace pollen::desktop::ipc
