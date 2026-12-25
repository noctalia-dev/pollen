#pragma once

#include <string>
#include <vector>

namespace pollen::desktop::ipc::control_center {
  inline constexpr auto panel = "control-center";
  inline constexpr char kHomeLeft[] = "home_left";
  inline constexpr char kHomeRight[] = "home_right";
  inline constexpr char kShowTileLabels[] = "show_tile_labels";
  inline constexpr char kControls[] = "control_center_controls";
  inline constexpr char kId[] = "id";
  inline constexpr char kLabel[] = "label";
  inline constexpr char kIcon[] = "icon";
  inline constexpr char kPresentation[] = "presentation";
  inline constexpr char kAvailable[] = "available";
  inline constexpr char kTile[] = "tile";
  inline constexpr char kCard[] = "card";
  inline constexpr char kSpacer[] = "spacer";

  inline std::vector<std::string> defaultLeft() { return {"clock", "battery", "weather", "calendar", "media"}; }
  inline std::vector<std::string> defaultRight() {
    return {
        "profile",
        "spacer",
        "tile:wifi",
        "tile:bluetooth",
        "tile:notification",
        "tile:nightlight",
        "tile:recorder",
        "tile:power_profile",
        "spacer",
        "volume",
        "microphone",
        "brightness",
        "spacer",
        "system"
    };
  }
} // namespace pollen::desktop::ipc::control_center
