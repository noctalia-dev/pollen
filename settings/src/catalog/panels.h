#pragma once

#include <array>
#include <string>
#include <string_view>

namespace pollen {
  // A desktop panel whose place on the screen can be chosen.
  struct PanelInfo {
    std::string_view key, group;
    std::string_view widget; // Type of the bar widget that opens it.
    std::string_view icon;
    bool attached; // Joins its bar by default. The others float in the center.

    std::string placement() const { return "shell.panel." + std::string(key) + "_placement"; }
    std::string position() const { return "shell.panel." + std::string(key) + "_position"; }
    std::string nearClick() const { return "shell.panel.open_near_click_" + std::string(key); }
  };

  inline constexpr std::array<PanelInfo, 6> panelInfos{{
      {"control_center", "control-center", "control-center", "adjustments", true},
      {"launcher", "launcher", "launcher", "apps", false},
      {"session", "session-menu", "session", "power", true},
      {"clipboard", "clipboard", "clipboard", "clipboard", false},
      {"wallpaper", "wallpaper-picker", "wallpaper", "photo", true},
      {"workspace_layout", "workspace-layout", "workspace_layout", "layout-columns", true},
  }};
} // namespace pollen
