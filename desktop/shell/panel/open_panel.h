#pragma once

#include "core/timer_manager.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "shell/dialogs/layer_popup_host.h"
#include "shell/panel/panel_card.h"
#include "shell/panel/panel_click_shield.h"
#include "shell/panel/panel_placement.h"
#include "shell/panel/panel_reveal.h"
#include "shell/panel/surface_clear_wait.h"
#include "shell/wayland/layer_surface.h"
#include "ui/signal.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

class WaylandConnection;
class ConfigService;
class Panel;
class PanelBackdrop;
class RenderContext;
class RenderTarget;
class SelectDropdownPopup;
struct KeyboardEvent;
struct PanelBarHooks;
struct PanelOpenRequest;
struct PointerEvent;
struct wl_output;

// One panel on screen: its surface, scene, animations and input, from the first Wayland request until close().
//
// Handlers running in the panel may close it. close() takes down everything on screen at once, but the object has to
// outlive those handlers: they return into its input dispatcher, animation manager and event methods.
class OpenPanel {
public:
  struct Context {
    WaylandConnection& wayland;
    const ConfigService& config;
    RenderContext& renderContext;
    PanelBackdrop& backdrop;
    const PanelBarHooks& bars;
    // Whether a fullscreen window hides the Top layer on this output.
    std::function<bool(wl_output*)> fullscreenShown;
    // The user dismissed the panel.
    std::function<void()> dismiss;
    // The close animation or the clear frame is over: call close().
    std::function<void(OpenPanel&)> closeFinished;
    std::function<void()> closeContextMenu;
    // Closes the panel this one replaces in place. Unset when there is none.
    std::function<std::optional<PanelCard::Previous>(const RenderTarget&)> takeOver;
    // Whether the panel this one replaces is still joined to the same bar.
    std::function<bool(const OpenPanel&)> hostTaken;
  };

  // The output must have usable geometry. Places the panel, but sends nothing to the compositor yet. inheritedShade is
  // the shade() of the panel this one replaces on the output, or 0.
  OpenPanel(
      Context context, std::string id, Panel& panel, const PanelOpenRequest& request, std::string sourceBar,
      std::span<const panel_placement::BarSlot> bars, float inheritedShade
  );
  ~OpenPanel();

  OpenPanel(const OpenPanel&) = delete;
  OpenPanel& operator=(const OpenPanel&) = delete;

  // Can process queued Wayland events, so callbacks may arrive while it runs. False when there is no surface.
  [[nodiscard]] bool show();
  // Starts the close animation. False when there is nothing to animate and the panel can close right away.
  [[nodiscard]] bool animateClose();
  // Like animateClose(), but another panel opens meanwhile: this one stops updating and ignores all input. When the
  // other one opens on the same output, it also takes over the shade.
  [[nodiscard]] bool leave(bool handOverShade);
  // Whether this panel can continue the shape of the open one, because both hang off the same bar in the same spot.
  [[nodiscard]] bool replacesInPlace(const OpenPanel& previous) const;
  // Like leave(), but stays as it is until the other panel calls handOver() for its first frame.
  void waitForHandOver();
  // An attached panel normally asks for the keyboard a moment after it opens. Needs a mapped surface.
  void takeKeyboard();
  [[nodiscard]] bool waitingForHandOver() const noexcept { return m_waitingForHandOver; }
  [[nodiscard]] PanelCard::Previous handOver(const RenderTarget& target) const;
  // Whether the request shows this closing panel in the same place, so it can turn around.
  [[nodiscard]] bool canReopen(const PanelOpenRequest& request, std::string_view sourceBar) const;
  void reopen();
  // Presents an empty frame and reports closeFinished after it. False when the compositor cannot report the frame.
  [[nodiscard]] bool clearForCapture();
  // The panel is told, then everything on screen goes. Only destruction may follow.
  void close();

  [[nodiscard]] const std::string& id() const noexcept { return m_id; }
  [[nodiscard]] Panel& panel() const noexcept { return m_panel; }
  // Valid until close().
  [[nodiscard]] LayerSurface& surface() const noexcept { return *m_surface; }
  [[nodiscard]] InputDispatcher& input() noexcept { return m_input; }
  [[nodiscard]] wl_output* output() const noexcept { return m_output; }
  // Bar that opened the panel; empty when none was recorded.
  [[nodiscard]] const std::string& sourceBar() const noexcept { return m_sourceBar; }
  // Bar the panel is joined to. Empty when it floats or grows from the frame or display edge.
  [[nodiscard]] const std::string& hostBar() const noexcept { return m_hostBar; }
  [[nodiscard]] bool closing() const noexcept { return m_closing != nullptr; }
  [[nodiscard]] bool transitionActive() const noexcept;
  // How far the desktop behind the panel is shaded, from 0 to 1.
  [[nodiscard]] float shade() const noexcept;
  [[nodiscard]] std::optional<LayerPopupParentContext> popupParentContext() const;

  bool onPointerEvent(const PointerEvent& event);
  bool onKeyboardEvent(const KeyboardEvent& event);
  void onKeyboardFocusLost(wl_surface* surface);
  void onConfigReloaded();
  void requestLayout();
  void onBarRevealSettled(wl_output* output, std::string_view barName);
  void onBarLayerChanged(wl_output* output, std::string_view barName, std::string_view layerPolicy);

  // Updates the panel unless it asks to be left alone for now.
  void refresh();
  void animateLayout(Node& owner, float from, float to, std::function<void(float)> apply);
  void updateBackdrop();
  void focusArea(InputArea* area);
  void closeSelectDropdown();
  // Popups with this panel's surface as parent.
  void beginAttachedPopup();
  void endAttachedPopup();

private:
  void measureOutput();
  void setPlacement(const panel_placement::Placement& placement);
  void refreshPlacement(std::span<const panel_placement::BarSlot> bars);
  // Layer while the panel has no host bar.
  [[nodiscard]] LayerShellLayer unhostedLayer(std::span<const panel_placement::BarSlot> bars) const;
  void setLayer(LayerShellLayer layer);
  void giveUpInput(bool handOverShade);
  [[nodiscard]] LayerSurface* hostSurface() const;
  void activateClickShield();
  void restoreInput();
  [[nodiscard]] bool selectDropdownOpen() const;

  void prepareFrame(bool needsUpdate, bool needsLayout);
  void buildScene(std::uint32_t width, std::uint32_t height);
  void applyPendingFocus();
  void syncPointerHover();
  // Pointer and key handling often only affects visual state: relayout only when the scene asks for it.
  void requestDirtyFrame(bool deferLayout = false);

  void startAttachedOpenAnimation();
  // Takes an auto-hide host bar along with the reveal.
  void moveBar();
  void animateReveal();
  void applyReveal();
  // Move the card's input and material with it.
  void onCardMoved();
  [[nodiscard]] float detachedBackgroundOpacity() const noexcept;
  void updateCardOpacity();

  Context m_context;
  const std::string m_id;
  Panel& m_panel;
  wl_output* const m_output;
  const std::string m_sourceBar;
  std::string m_hostBar;
  std::string m_pendingOpenContext;
  bool m_dismissOutside = false;

  std::unique_ptr<LayerSurface> m_surface;
  LayerShellLayer m_layer = LayerShellLayer::Top;
  PanelClickShield m_clickShield;
  // m_sceneRoot must be destroyed before m_animations: ~Node() calls cancelForOwner().
  AnimationManager m_animations;
  std::unique_ptr<Node> m_sceneRoot;
  Signal<>::ScopedConnection m_paletteConn;
  InputDispatcher m_input;

  panel_placement::Request m_placementRequest;
  PanelCard m_card;
  PanelReveal m_reveal;
  // Shade at the start of the reveal.
  float m_shadeFrom = 0.0F;
  float m_detachedBackgroundOpacity = 1.0F;
  Timer m_keyboardRelaxTimer;
  SurfaceClearWait m_captureClear;
  std::unique_ptr<SelectDropdownPopup> m_selectPopup;
  std::size_t m_attachedPopupCount = 0;
  bool m_pointerInside = false;
  bool m_animatedLayout = false;
  AnimationManager::Id m_layoutAnimation = 0;
  const Node* m_layoutOwner = nullptr;
  bool m_attachedOpenAnimationPending = false;
  bool m_clearedForCapture = false;
  bool m_left = false;
  bool m_shadeHandedOver = false;
  bool m_waitingForHandOver = false;
  // Set while closing. The deferred end of a close holds it weakly, so reopening the panel, closing it another way or
  // destroying it cancels that end.
  std::shared_ptr<void> m_closing;
};
