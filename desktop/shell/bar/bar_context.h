#pragma once

#include <functional>

namespace umbriel {
  class DesktopState;
}
class WaylandConnection;
class ConfigService;
class RenderContext;
class WidgetFactory;
struct BarInstance;
struct wl_output;
struct wl_surface;
namespace pollen::desktop::bar {
  class WidgetActionDispatcher;
}

enum class BarEditMode { Off, Desktop, Bars };

// What Bar lends to each of its instances.
struct BarContext {
  umbriel::DesktopState& platform;
  WaylandConnection& wayland;
  const ConfigService& config;
  RenderContext& renderContext;
  const WidgetFactory& widgetFactory;
  const pollen::desktop::bar::WidgetActionDispatcher& actions;
  // Something outside the bar, such as its open panel, keeps it shown.
  std::function<bool(const BarInstance& instance)> autoHideSuppressed;
  // Bar ignores a popup whose surface it no longer tracks, as when a bar being destroyed closes its popups.
  std::function<void(wl_surface* surface, bool open)> attachedPopupChanged;
  std::function<void(wl_output*)> barRaised;
  BarEditMode editMode = BarEditMode::Off;
  bool desktopEditing() const { return editMode != BarEditMode::Off; }
};
