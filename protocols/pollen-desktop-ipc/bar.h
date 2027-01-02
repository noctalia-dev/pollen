#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

namespace pollen::desktop::ipc {
  inline std::string barWidgetBase(std::string_view type) {
    // Plugin ids may contain dots, which separate keys in config paths.
    std::string base(type);
    std::ranges::replace(base, '.', '_');
    return base;
  }

  template <class Taken> std::string nextBarWidgetName(std::string_view type, Taken taken) {
    auto base = barWidgetBase(type);
    if (!taken(base)) {
      return base;
    }
    for (std::size_t i = 2;; ++i) {
      auto name = base + "_" + std::to_string(i);
      if (!taken(name)) {
        return name;
      }
    }
  }

  inline std::optional<std::string_view> barWidgetSuffix(std::string_view name, std::string_view type) {
    if (type.empty() || !name.starts_with(barWidgetBase(type))) {
      return {};
    }
    name.remove_prefix(type.size());
    if (name.empty()) {
      return name;
    }
    if (!name.starts_with('_')) {
      return {};
    }
    name.remove_prefix(1);
    if (name.empty() || name.front() == '0' || name == "1" || name.find_first_not_of("0123456789") != name.npos) {
      return {};
    }
    return name;
  }

  inline constexpr std::string_view kGroupTokenPrefix = "group:";
  inline constexpr char kMonitorWidget[] = "widget";
  inline constexpr char kBarBaseline[] = "bar_baseline";
  inline constexpr char kWidgetDetail[] = "detail_field";
  namespace bar_radius {
    inline constexpr char all[] = "radius";
    inline constexpr char topLeft[] = "radius_top_left";
    inline constexpr char topRight[] = "radius_top_right";
    inline constexpr char bottomLeft[] = "radius_bottom_left";
    inline constexpr char bottomRight[] = "radius_bottom_right";
  } // namespace bar_radius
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
