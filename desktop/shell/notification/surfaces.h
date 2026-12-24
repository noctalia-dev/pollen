#pragma once

#include "shell/notification/surface.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace umbriel {
  class DesktopState;
}

// The outputs that show toasts, with one ToastSurface each: every configured monitor, or the focused output
// when toasts follow it.
class ToastSurfaces {
public:
  // `cards` must outlive the surfaces.
  ToastSurfaces(
      WaylandConnection& wayland, umbriel::DesktopState& platform, ConfigService& config, RenderContext& renderContext,
      ToastCardBuilder& cards, ToastSurface::Callbacks callbacks
  );

  auto begin() const noexcept { return m_surfaces.begin(); }
  auto end() const noexcept { return m_surfaces.end(); }
  bool empty() const noexcept { return m_surfaces.empty(); }

  // Reads which output is focused and whether toasts follow it.
  void updateFocus();
  bool followsFocus() const noexcept { return m_followsFocus; }
  // nullptr unless toasts follow the focus.
  wl_output* focusedOutput() const noexcept { return m_focusedOutput; }
  bool isUsable(wl_output* output) const;

  // Creates, updates and drops surfaces to match the config and the connected outputs. While toasts follow
  // the focus, outputs in `targets` keep their surface after losing it.
  void sync(std::vector<wl_output*> targets);
  void clear();

  // Bottom of the area toasts are placed in: that of `target`, or of the tallest output when null.
  float placementBottom(wl_output* target) const;
  // Render scale of an output with a surface, to measure cards before they are built.
  float renderScale() const;

  bool onPointerEvent(const PointerEvent& event);
  bool onKeyboardEvent(const KeyboardEvent& event);

private:
  bool isSelected(const WaylandOutput& output) const;
  std::uint32_t expectedHeight(const WaylandOutput& output) const;

  WaylandConnection& m_wayland;
  umbriel::DesktopState& m_platform;
  ConfigService& m_config;
  RenderContext& m_renderContext;
  ToastCardBuilder& m_cards;
  ToastSurface::Callbacks m_callbacks;

  std::vector<std::unique_ptr<ToastSurface>> m_surfaces;
  std::string m_lastPosition;
  std::vector<std::string> m_lastMonitorSelectors;
  std::vector<wl_output*> m_targets;
  bool m_followsFocus = false;
  wl_output* m_focusedOutput = nullptr;
};
