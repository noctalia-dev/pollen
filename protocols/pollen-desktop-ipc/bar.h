#pragma once

#include <string_view>

namespace pollen::desktop::ipc {
  inline constexpr std::string_view kGroupTokenPrefix = "group:";
  inline constexpr char kMonitorWidget[] = "widget";
  inline constexpr char kBarBaseline[] = "bar_baseline";
  inline constexpr char kWidgetDetail[] = "detail_field";
  namespace group {
    inline constexpr char groups[] = "group";
    inline constexpr char id[] = "id";
    inline constexpr char members[] = "members";
    inline constexpr char enabled[] = "enabled";
    inline constexpr char background[] = "background";
    inline constexpr char color[] = "color";
    inline constexpr char borderColor[] = "border_color";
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
  } // namespace group
  namespace widget_actions {
    inline constexpr char root[] = "widget_actions";
    inline constexpr char gestures[] = "gestures";
    inline constexpr char commands[] = "commands";
    inline constexpr char verb[] = "verb";
    inline constexpr char label[] = "label";
    inline constexpr char description[] = "description";
    inline constexpr char arguments[] = "arguments";
    inline constexpr char required[] = "required";
    inline constexpr char types[] = "types";
    inline constexpr char defaults[] = "defaults";
    inline constexpr char reserved[] = "reserved";
    inline constexpr char instances[] = "instances";
    inline constexpr char monitors[] = "monitors";
    inline constexpr char none[] = "none";
    inline constexpr char exec[] = "exec";
  } // namespace widget_actions
  // The parts of a bar no widget covers: its config table, and the type that lists its default actions.
  inline constexpr char kEmptySpace[] = "empty_space";
  inline constexpr std::string_view kAutoHide = "auto_hide";
  inline constexpr std::string_view kAutoHideOff = "off";
  inline constexpr std::string_view kAutoHideOn = "on";
  inline constexpr std::string_view kAutoHideSmart = "smart";
  inline constexpr std::string_view kFitContent = "fit_content";
} // namespace pollen::desktop::ipc
