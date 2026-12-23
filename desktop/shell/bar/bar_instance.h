#pragma once

#include "config/config_service.h"
#include "core/timer_manager.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/node.h"
#include "shell/bar/bar_hover.h"
#include "shell/bar/bar_lane.h"
#include "shell/wayland/layer_surface.h"
#include "ui/signal.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

struct BarContext;
struct WaylandOutput;

struct BarInstance {
  // The context must outlive the instance.
  BarInstance(const BarContext& context, const WaylandOutput& onOutput, std::size_t index, const BarConfig& config);
  ~BarInstance();

  // Where the surface sits on its output, from its anchors and margins.
  std::pair<float, float> originOnOutput(const WaylandOutput& outputInfo) const;
  // Leaves the point as it is when the output has no usable geometry.
  std::pair<float, float> toOutputLocal(float surfaceX, float surfaceY) const;
  // For actions with no widget to anchor to: the panel anchors at the given surface-local point instead.
  void openPanelAt(float surfaceX, float surfaceY, std::string_view panelId, std::string_view context, bool toggle);

  std::uint32_t outputName = 0;
  wl_output* output = nullptr;
  std::int32_t outputLogicalX = 0;
  std::int32_t outputLogicalY = 0;
  std::int32_t outputLogicalWidth = 0;
  std::int32_t outputLogicalHeight = 0;
  std::size_t barIndex = 0;
  BarConfig barConfig;
  std::unique_ptr<LayerSurface> surface;
  // sceneRoot must be destroyed before `animations` — ~Node() calls cancelForOwner().
  AnimationManager animations;
  std::unique_ptr<Node> sceneRoot;
  Node* slideRoot = nullptr;
  float slideHiddenDx = 0.0F;
  float slideHiddenDy = 0.0F;
  InputDispatcher inputDispatcher;
  // Gestures for the parts of the bar no widget covers. The sink is never mounted in the scene; it
  // is used only for its scroll-detent accumulator, so dead-zone scrolling quantizes like a widget.
  pollen::desktop::bar::WidgetActionBindings deadZoneBindings;
  InputArea deadZoneAxisSink;
  float hideOpacity = 1.0F;
  // IPC hide also removes the edge trigger and releases the zone until shown again.
  bool ipcLayoutReleased = false;
  Timer autoHideDelayTimer;
  // smart_auto_hide: active workspace empty (or overview open) — keep the bar visible.
  bool smartAutoHidePinnedVisible = false;
  BarPointer pointer;
  std::size_t attachedPopupCount = 0;
  // An Auto-layer bar is promoted to Overlay for the lifetime of its attached panel.
  bool attachedPanelOpen = false;
  // Keep frame callbacks available until the panel-close hide/reveal has been painted.
  bool autoLayerDemotionPending = false;
  std::uint64_t autoLayerTransitionGeneration = 0;
  std::optional<std::uint64_t> autoLayerSettledGeneration;
  InputRect body{};
  int inwardOutset = 0;
  // Keep both buffers so animated targets need no per-frame allocation.
  std::optional<std::vector<InputRect>> inputRegion;
  std::vector<InputRect> nextInputRegion;

  bool materialReady = false;
  Node* contentClip = nullptr;
  // Unclipped layer between the bar background and contentClip; hosts the hover pills of
  // capsule-less widgets so they neither affect layout nor get clipped at section boundaries.
  Node* hoverUnderlay = nullptr;
  std::array<BarLane, 3> lanes; // start, center, end

  BarHover hover{animations, inputDispatcher, pointer, lanes, [this] { surface->requestLayout(); }};

  Signal<>::ScopedConnection paletteConn;

private:
  const BarContext& m_context;
};
