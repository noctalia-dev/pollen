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

    std::string placement() const { return "shell.panel." + std::string(key) + "_placement"; }
    std::string position() const { return "shell.panel." + std::string(key) + "_position"; }
    std::string nearClick() const { return "shell.panel.open_near_click_" + std::string(key); }
  };

  inline constexpr std::array<PanelInfo, 6> panelInfos{{
      {"control_center", "control-center", "control-center", "adjustments"},
      {"launcher", "launcher", "launcher", "apps"},
      {"session", "session-menu", "session", "power"},
      {"clipboard", "clipboard", "clipboard", "clipboard"},
      {"wallpaper", "wallpaper-picker", "wallpaper", "photo"},
      {"workspace_layout", "workspace-layout", "workspace_layout", "layout-columns"},
  }};
} // namespace pollen
