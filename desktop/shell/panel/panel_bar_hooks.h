#pragma once

#include "shell/panel/panel_placement.h"
#include "wayland/surface.h"

#include <functional>
#include <optional>
#include <string_view>
#include <vector>

class LayerSurface;
struct wl_output;

// A bar that slides along with its panel.
struct BarSlide {
  float offset = 0.0F;  // How far the bar still is from its resting place.
  float overlap = 0.0F; // How deep the panel's body reaches into the bar, so they stay joined if one lags a frame.
};

// What an open panel needs from the bars. Bars are identified by output and name, because a config reload replaces
// their surfaces.
struct PanelBarHooks {
  std::function<std::vector<panel_placement::BarSlot>(wl_output*)> slots;
  // The bar surface rects on an output, in output-local coordinates. The click shield's input region excludes them so
  // clicks on bar widgets keep flowing to the bar while a panel is open.
  std::function<std::vector<InputRect>(wl_output*)> surfaceRects;
  // Surface a panel attached to this bar joins, or null while the bar has none.
  std::function<LayerSurface*(wl_output*, std::string_view)> hostSurface;
  std::function<void(wl_output*, std::string_view, bool)> setPanelOpen;
  // Whether the bar stands still, so its material and the panel's can join.
  std::function<bool(wl_output*, std::string_view)> settled;
  // Slides an auto-hide bar with the panel's reveal progress, in the given direction. A closing panel takes the bar
  // along only if nothing else keeps it shown.
  std::function<void(wl_output*, std::string_view, float progress, bool opening)> follow;
  // Unset while the bar is not following a panel.
  std::function<std::optional<BarSlide>(wl_output*, std::string_view)> slide;
  // Finishes showing an auto-hide bar without the panel.
  std::function<void(wl_output*, std::string_view)> reveal;
};
