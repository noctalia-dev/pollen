#pragma once

#include "config/config_types.h"
#include "core/timer_manager.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/node.h"
#include "shell/bar/bar_empty_space.h"
#include "shell/bar/bar_hover.h"
#include "shell/bar/bar_lane.h"
#include "shell/bar/reorder_geometry.h"
#include "shell/dialogs/layer_popup_host.h"
#include "shell/panel/panel_bar_hooks.h"
#include "ui/signal.h"
#include "wayland/layer_surface.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct BarContext;
struct PointerEvent;
struct WaylandOutput;

// One bar on one output: its surface, scene, reveal state and input.
struct BarInstance {
  // The context must outlive the instance.
  BarInstance(const BarContext& context, const WaylandOutput& onOutput, std::size_t index, BarConfig config);
  ~BarInstance();

  [[nodiscard]] bool createSurface(const WaylandOutput& onOutput);
  // Keeps the surface. Only for changes that leave the surface fields of the config alone.
  void rebuildContents(const BarConfig& newConfig);
  bool matchesGeometry(const WaylandOutput& outputInfo) const;

  // Where the surface sits on its output, from its anchors and margins.
  std::pair<float, float> originOnOutput(const WaylandOutput& outputInfo) const;
  // Leaves the point as it is when the output has no usable geometry.
  std::pair<float, float> toOutputLocal(float surfaceX, float surfaceY) const;
  // For actions with no widget to anchor to: the panel anchors at the given surface-local point instead.
  void
  openPanelAt(float surfaceX, float surfaceY, std::string_view panelId, std::string_view panelContext, bool toggle);
  std::optional<LayerPopupParentContext> popupParentContext() const noexcept;

  bool effectivelyVisible() const noexcept;
  bool contentVisuallyShown() const noexcept;
  bool acceptsPointerInput() const noexcept;
  // Only the strip at the screen edge takes input, to reveal a hidden bar.
  bool waitsForEdgeTrigger() const noexcept;
  bool reservesExclusiveZone() const noexcept;
  bool canHostPanel() const noexcept;
  // The bar is fully shown and its material covers its body.
  bool materialReady() const noexcept { return m_materialReady; }
  bool released() const noexcept { return m_released; }

  // Auto rests on Top and is promoted to Overlay while an attached panel needs it.
  LayerShellLayer restingLayer() const;
  LayerShellLayer effectiveLayer() const;
  void setLayerPolicy(std::string_view layer);
  void syncDesktopEditing();

  void setIpcVisible(bool visible);
  void setAutoHide(BarAutoHide mode);
  void setAttachedPanelOpen(bool open);
  void setAttachedPopupOpen(bool open);
  void toggleReserveSpace();

  // No-ops on a bar without auto-hide.
  void reveal();
  // Keeps a pending delayed hide, or waits auto_hide_delay_ms outside smart mode, unless `immediate`.
  void hide(bool immediate = false);
  // Whether auto-hide applies now that the pointer is elsewhere.
  bool pointerHideAllowed() const noexcept;
  bool autoHideSuppressed() const;
  void hideIfIdle();
  // See PanelBarHooks::follow. Any other reveal or hide takes the bar back.
  void followPanel(float progress, bool opening);
  std::optional<BarSlide> panelSlide() const noexcept;
  void syncSmartAutoHide(bool workspacePeekActive);

  void applyMaterial();
  // Exclusive zone and material follow the visible content.
  void syncChrome();

  bool needsFrameTick() const;
  bool wantsSecondTicks() const;

  bool routeToWidgets(const PointerEvent& event);
  void pointerEnter(const PointerEvent& event);
  void pointerLeave();
  void pointerMotion(const PointerEvent& event);
  bool pointerButton(const PointerEvent& event);
  void pointerAxis(const PointerEvent& event);
  void clearPointerState();
  // Grabbed popups often swallow Leave; takes the pointer state from the compositor instead.
  void resyncPointer();
  void rearmTooltip();
  // Requests a frame if input changed any widget.
  void requestDirtyFrame();

  std::uint32_t outputName = 0;
  wl_output* output = nullptr;
  std::size_t barIndex = 0;
  BarConfig barConfig;
  std::unique_ptr<LayerSurface> surface;
  // sceneRoot must be destroyed before `animations`: ~Node() calls cancelForOwner().
  AnimationManager animations;
  std::unique_ptr<Node> sceneRoot;
  InputDispatcher inputDispatcher;
  BarEmptySpace emptySpace;
  BarPointer pointer;
  std::size_t attachedPopupCount = 0;
  std::size_t hoverPopupCount = 0;
  InputRect body{};
  int inwardOutset = 0;
  // The region the surface last published.
  std::optional<std::vector<InputRect>> inputRegion;

  Node* contentClip = nullptr;
  // Unclipped layer between the bar background and contentClip; hosts the hover pills of
  // plain widgets so they neither affect layout nor get clipped at section boundaries.
  Node* hoverUnderlay = nullptr;
  std::array<BarLane, 3> lanes; // start, center, end
  pollen::desktop::bar::ReorderGeometry reorderGeometry;
  std::unique_ptr<shell::reorder::Overlay> reorder;
  BarHover hover{animations, inputDispatcher, pointer, lanes, [this] { surface->requestLayout(); }};

private:
  void buildScene(std::uint32_t width, std::uint32_t height);
  void createScene(float width, float height);
  void prepareFrame(bool needsUpdate, bool needsLayout);
  void tick(float deltaMs);
  void applySurfaceSpec();
  void syncLayer();
  void syncExclusiveZone();
  void syncInputRegion();
  void syncMinimizeTargets();
  void syncSlide();
  void animateSlide(bool visible);
  // Before another movement: drops a pending hide, the running animation and the panel the bar follows.
  void stopSlide();
  // Whether the bar would hide at once if its panel were gone.
  bool hidesWithPanel() const noexcept;
  // Keeps the deadline of a hide that is already pending.
  void scheduleHide(std::int32_t delayMs);
  void setHideOpacity(float opacity);
  void finishAutoLayerTransition();
  void showTooltipFor(InputArea* hoveredArea);

  const BarContext& m_context;
  std::int32_t m_outputLogicalX;
  std::int32_t m_outputLogicalY;
  std::int32_t m_outputLogicalWidth;
  std::int32_t m_outputLogicalHeight;
  Node* m_slideRoot = nullptr;
  float m_slideHiddenDx = 0.0F;
  float m_slideHiddenDy = 0.0F;
  float m_hideOpacity = 1.0F;
  AnimationManager::Id m_slideId = 0;
  // Where the bar and its panel were when the bar started to follow.
  struct PanelLead {
    float progress;
    float hideOpacity;
    bool opening;
  };
  std::optional<PanelLead> m_panelLead;
  // IPC hide also removes the edge trigger and releases the zone until shown again.
  bool m_released = false;
  bool m_hasMinimizeTargets = false;
  Timer m_autoHideDelayTimer;
  // Smart auto-hide: active workspace empty (or overview open), keep the bar visible.
  bool m_smartPinnedVisible = false;
  bool m_materialReady = false;
  // An Auto-layer bar is promoted to Overlay for the lifetime of its attached panel.
  bool m_attachedPanelOpen = false;
  // Keep frame callbacks available until the panel-close hide/reveal has been painted.
  bool m_autoLayerDemotionPending = false;
  std::uint64_t m_autoLayerTransitionGeneration = 0;
  std::optional<std::uint64_t> m_autoLayerSettledGeneration;
  // Keep both buffers so animated targets need no per-frame allocation.
  std::vector<InputRect> m_nextInputRegion;
  std::shared_ptr<void> m_aliveGuard = std::make_shared<int>(0);
  Signal<>::ScopedConnection m_paletteConn;
};
