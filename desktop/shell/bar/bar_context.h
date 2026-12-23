#pragma once

#include <functional>

class CompositorPlatform;
class ConfigService;
class RenderContext;
class WidgetFactory;
struct wl_surface;
namespace pollen::desktop::bar {
  class WidgetActionDispatcher;
}

// What Bar lends to each of its instances.
struct BarContext {
  CompositorPlatform& platform;
  const ConfigService& config;
  RenderContext& renderContext;
  const WidgetFactory& widgetFactory;
  const pollen::desktop::bar::WidgetActionDispatcher& actions;
  // Bar ignores a popup whose surface it no longer tracks, as when a bar being destroyed closes its popups.
  std::function<void(wl_surface* surface, bool open)> attachedPopupChanged;
};
