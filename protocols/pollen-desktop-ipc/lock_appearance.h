#pragma once

namespace pollen::desktop::ipc::appearance {
  struct Panel {
    float opacity = 1.0F;
    bool blur = true;
    bool operator==(const Panel&) const = default;
  };

  inline constexpr auto panelOpacity = "panel_opacity";
  inline constexpr auto panelBlur = "panel_blur";
  inline constexpr auto wallpapers = "wallpapers";
  inline constexpr auto defaultPath = "default_path";
  inline constexpr auto timeFormat = "time_format";
  inline constexpr auto dateFormat = "date_format";
  inline constexpr auto cornerRadiusScale = "corner_radius_scale";
  inline constexpr auto buttonBorders = "button_borders";
  inline constexpr auto passwordStyle = "password_style";

  inline constexpr auto defaultStyle = "default";
  inline constexpr auto randomStyle = "random";
} // namespace pollen::desktop::ipc::appearance
