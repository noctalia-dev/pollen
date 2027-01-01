#pragma once

#include "config/config_types.h"
#include "core/ui_phase.h"
#include "ipc/ipc_invocation_context.h"
#include "render/animation/animation_manager.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "shell/bar/widget_action.h"
#include "shell/bar/widget_gesture.h"
#include "ui/palette.h"
#include "wayland/surface.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class Box;
class Glyph;
class InputArea;
class Label;
class MinimizeTargets;
struct PointerEvent;

namespace pollen::desktop::bar {
  class WidgetActionDispatcher;
}

// Which side of the value the glyph sits on (`glyph_position`). With peek on, the value reveals on the other side.
enum class GlyphPosition : std::uint8_t { Before, After };

class Widget {
public:
  // Whether a panel action opens the panel or toggles it.
  enum class PanelActivation : std::uint8_t { Toggle, Open };

  using UpdateCallback = std::function<void()>;
  using RedrawCallback = std::function<void()>;
  using FrameTickRequestCallback = std::function<void()>;
  using PanelToggleCallback = std::function<void(
      std::string_view panelId, std::string_view context, std::optional<float> anchorSurfaceX,
      std::optional<float> anchorSurfaceY, PanelActivation activation
  )>;

  virtual ~Widget();

  virtual void create() = 0;
  void layout(Renderer& renderer, float containerWidth, float containerHeight) {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    doLayout(renderer, containerWidth, containerHeight);
    layoutCustomLabel(renderer, containerWidth, containerHeight);
    measureEditPlaceholder(renderer);
    applyCommonGlyphVisibility();
    syncOuterFromRoot();
  }
  void update(Renderer& renderer) {
    UiPhaseScope updatePhase(UiPhase::Update);
    doUpdate(renderer);
    syncOuterFromRoot();
  }
  virtual void onFrameTick(float deltaMs) { (void)deltaMs; }
  virtual bool needsFrameTick() const { return false; }
  // True when the widget renders a value that changes every second. The bar uses
  // this to decide whether it needs second-precision time ticks at all.
  virtual bool wantsSecondTicks() const { return false; }
  virtual bool onPointerEvent(const PointerEvent& event) {
    (void)event;
    return false;
  }

  virtual bool noGapAroundMe() const noexcept { return false; }
  // Takes a share of its lane's free space (start and end lanes only; the center lane sizes to its content).
  virtual bool expandsInLane() const noexcept { return false; }
  virtual bool canShrinkInLane() const noexcept { return false; }
  // The budget is for root() alone. Background padding, labels and gaps are already accounted for.
  virtual bool constrainMain(Renderer&, float) { return false; }
  bool constrainInLane(Renderer& renderer, float available, float containerWidth, float containerHeight) {
    if (!constrainMain(renderer, available)) {
      return false;
    }
    layoutCustomLabel(renderer, containerWidth, containerHeight);
    applyCommonGlyphVisibility();
    syncOuterFromRoot();
    return true;
  }
  virtual int inwardOutset(const BarConfig&) const noexcept { return 0; }
  // Surface coordinates, after widget-local clipping. Only actual targets belong here, not shadow pixels.
  virtual void appendOverflowInput(std::vector<InputRect>&) const {}
  virtual void appendMinimizeTargets(MinimizeTargets&) const {}
  void setBarOverflowAllowed(bool allowed) noexcept { m_barOverflowAllowed = allowed; }
  bool barOverflowAllowed() const noexcept { return m_barOverflowAllowed; }
  void setBarBackgroundThickness(float fraction) noexcept { m_barBackgroundThickness = fraction; }
  float barBackgroundThickness() const noexcept { return m_barBackgroundThickness; }
  // Layout-only or non-interactive bar widgets: clicks pass through to bar empty-space handlers.
  virtual bool isBarClickThrough() const noexcept { return m_nonInteractive; }
  // Widgets with interactive sub-items (workspaces, dock, tray) manage hover per item and
  // opt out of the bar's generic whole-widget hover highlight.
  virtual bool wantsBarHoverHighlight() const noexcept { return !m_nonInteractive; }
  // Whether the hover box tints while the widget is hovered. The box still sizes the hit target.
  virtual bool wantsBarHoverTint() const noexcept { return true; }

  // The node this widget built. Widgets size and position it in doLayout().
  Node* root() const noexcept { return m_innerRoot; }
  // The node the bar mounts: a transparent InputArea wrapping root(), carrying gesture actions.
  Node* outerNode() const noexcept { return m_outer ? m_outer.get() : m_outerPtr; }
  float width() const noexcept;
  float height() const noexcept;

  std::unique_ptr<Node> releaseRoot();

  // Merges the four binding layers and installs handlers on the gesture area. Re-runs on reload.
  void resolveGestureBindings(
      std::string_view widgetType, const WidgetConfig* widgetConfig,
      const pollen::desktop::bar::WidgetActionBindings::ActionTable* barActions, std::string_view barContext,
      const pollen::desktop::bar::WidgetActionDispatcher* dispatcher
  );
  void applyCommonOptions(const CommonWidgetOptions& options, std::string_view logContext);
  void setActionContext(IpcInvocationContext context) { m_actionContext = std::move(context); }
  const IpcInvocationContext& actionContext() const noexcept { return m_actionContext; }
  const pollen::desktop::bar::WidgetActionBindings& gestureBindings() const noexcept { return m_gestureBindings; }

  void setAnimationManager(AnimationManager* mgr) noexcept;
  void setUpdateCallback(UpdateCallback callback);
  void setRedrawCallback(RedrawCallback callback);
  void setFrameTickRequestCallback(FrameTickRequestCallback callback);
  void setPanelToggleCallback(PanelToggleCallback callback);
  enum class PopupKind { Hover, Grab };
  void setAttachedPopupCallback(std::function<void(PopupKind, bool)> callback) {
    m_attachedPopupCallback = std::move(callback);
  }
  void setAttachedPopup(std::optional<PopupKind> kind) {
    if (m_attachedPopupCallback && m_attachedPopup != kind) {
      if (const auto previous = std::exchange(m_attachedPopup, kind)) {
        m_attachedPopupCallback(*previous, false);
      }
      if (kind) {
        m_attachedPopupCallback(*kind, true);
      }
    }
  }
  void setContentScale(float scale) noexcept { m_contentScale = scale; }
  float contentScale() const noexcept { return m_contentScale; }
  float fontScale() const noexcept { return m_contentScale * m_fontScale; }
  float fontScaleMultiplier() const noexcept { return m_fontScale; }
  // Configured family, weight and slant for this widget's text; callers pick the size with sized().
  const TextFont& labelFont() const noexcept { return m_labelFont; }
  float labelFontSize(bool vertical) const noexcept {
    return (vertical ? Style::fontSizeCaption : Style::fontSizeBody) * fontScale();
  }
  void setConfigName(std::string name) { m_configName = std::move(name); }
  std::string_view configName() const noexcept { return m_configName; }
  void setLaneIndex(std::size_t index) noexcept { m_laneIndex = index; }
  std::optional<std::size_t> laneIndex() const noexcept { return m_laneIndex; }
  void setAnchor(bool anchor) noexcept { m_anchor = anchor; }
  bool isAnchor() const noexcept { return m_anchor; }
  // Bar-owned gate: when false the bar never shows this widget's tooltips; widgets keep setting their content.
  bool showsTooltip() const noexcept { return m_showTooltip; }

  void setBarBackgroundSpec(WidgetBackgroundSpec spec) noexcept { m_barBackgroundSpec = std::move(spec); }
  void setWidgetForeground(std::optional<ColorSpec> color) noexcept { m_widgetForeground = color; }
  void setWidgetIconColor(std::optional<ColorSpec> color) noexcept { m_widgetIconColor = color; }
  void setNonInteractive(bool nonInteractive) noexcept;
  bool nonInteractive() const noexcept { return m_nonInteractive; }
  // Bar-owned: blocks all pointer input while the member is clipped out of a collapsed accordion.
  void setBarPointerSuppressed(bool suppressed) noexcept;
  bool barPointerSuppressed() const noexcept { return m_barPointerSuppressed; }
  const WidgetBackgroundSpec& barBackgroundSpec() const noexcept { return m_barBackgroundSpec; }
  void setBarShell(Node* shell) noexcept { m_barShell = shell; }
  Node* barShell() const noexcept { return m_barShell; }
  void setBarHoverBox(Box* box) noexcept { m_hoverBox = box; }
  Box* barHoverBox() const noexcept { return m_hoverBox; }
  void animateHover(Box* box, bool hovered);
  bool peekEnabled() const noexcept { return m_peekEnabled; }
  float peekDelayMs() const noexcept { return m_peekDelayMs; }
  // Bar-owned peek state: whether the value is (being) revealed, and the eased 0..1 reveal progress.
  bool peekExpanded() const noexcept { return m_peekExpanded; }
  void setPeekExpanded(bool expanded) noexcept { m_peekExpanded = expanded; }
  float peekProgress() const noexcept { return m_peekProgress; }
  void setPeekProgress(float progress) noexcept { m_peekProgress = progress; }
  // Owner token for the bar's peek animation; ~Widget cancels it.
  const void* peekAnimationOwner() const noexcept { return &m_peekProgress; }
  // Outermost node for flex layout and anchor alignment.
  Node* layoutBoundsNode() const noexcept { return m_barShell != nullptr ? m_barShell : outerNode(); }
  float resolvedBarBackgroundRadius(float width, float height) const noexcept;

  bool hasBarContent() const;
  // While bars are edited, a dimmed icon stands in for content that is currently hidden or empty.
  void addEditPlaceholder(std::string_view icon);
  void removeEditPlaceholder();
  bool showsEditPlaceholder() const noexcept;

  // Resolved primary label color: `[widget.*] color` when set, else `background.foreground` when the background is
  // enabled, else `fallback` (e.g. colorSpecFromRole(OnSurface)).
  ColorSpec widgetForegroundOr(const ColorSpec& fallback) const noexcept;
  // Resolved icon color: `[widget.*] icon_color` when set, else the foreground chain
  // (`color` → `background.foreground` → `fallback`), so a bare `color` still tints icons.
  ColorSpec widgetIconColorOr(const ColorSpec& fallback) const noexcept;

protected:
  void bindItemHover(InputArea& area, Box& box);
  void requestUpdate();
  void requestRedraw();
  void requestFrameTick();
  void requestPanelToggle(
      std::string_view panelId, std::string_view context = {}, std::optional<float> anchorSurfaceX = std::nullopt,
      std::optional<float> anchorSurfaceY = std::nullopt, PanelActivation activation = PanelActivation::Toggle
  );
  // Widgets that render the shared `custom_label` themselves (sysmon) opt out of the base
  // wrapper; their own options resolve the same `custom_label` key.
  void markCustomLabelHandled() noexcept { m_customLabelHandled = true; }
  void setRoot(std::unique_ptr<Node> root);
  void clearReleasedRoot() noexcept {
    m_outerPtr = nullptr;
    m_innerRoot = nullptr;
    m_gestureArea = nullptr;
  }
  // Runs the action bound to `gesture`, if any. Returns whether it was handled.
  bool dispatchGesture(pollen::desktop::bar::Gesture gesture);
  // Called just before a bound action runs, so a widget can snapshot state for an optimistic
  // update. Match on `action` when the update only makes sense for one verb.
  virtual void
  onGestureDispatch(pollen::desktop::bar::Gesture gesture, const pollen::desktop::bar::WidgetAction& action) {
    (void)gesture;
    (void)action;
  }
  virtual void doLayout(Renderer& renderer, float containerWidth, float containerHeight) = 0;
  virtual void doUpdate(Renderer& renderer) { (void)renderer; }
  // Opts the widget into peek: only the glyph shows until the widget is hovered.
  void setPeek(bool enabled, int delayMs) noexcept;

  struct GlyphValueLayout {
    Node* glyph = nullptr; // Glyph or Image, already measured; skipped when null or hidden
    Node* value = nullptr; // already measured; skipped when null or hidden
    GlyphPosition glyphPosition = GlyphPosition::Before;
    bool vertical = false;
    float horizontalGap = 0.0F; // applied only when both nodes are shown
    float verticalGap = 0.0F;
    float minCross = 0.0F; // Keep a stable height or width when a value disappears.
  };
  // Places glyph and value (direct children of root()) along the bar's main axis, sizes root(), applies peek.
  void layoutGlyphValue(const GlyphValueLayout& layout);
  // root() must already be sized to the full content laid out from 0 along the main axis. Clips root() to the
  // glyph plus the revealed share of the rest; returns the main-axis offset to add to every content position.
  float applyPeek(float contentMain, float glyphMain, GlyphPosition glyphPosition, bool vertical);

  float m_contentScale = 1.0F;
  float m_fontScale = 1.0F;
  TextFont m_labelFont{.weight = FontWeight::Medium};
  std::string m_customLabelText; // shared `custom_label` from the common widget options
  bool m_showGlyph = true;       // shared `show_glyph` from the common widget options
  std::string m_configName;
  std::optional<std::size_t> m_laneIndex;
  bool m_anchor = false;
  bool m_showTooltip = true;
  AnimationManager* m_animations = nullptr;
  UpdateCallback m_updateCallback;
  RedrawCallback m_redrawCallback;
  FrameTickRequestCallback m_frameTickRequestCallback;
  PanelToggleCallback m_panelToggleCallback;
  WidgetBackgroundSpec m_barBackgroundSpec{};
  std::optional<ColorSpec> m_widgetForeground;
  std::optional<ColorSpec> m_widgetIconColor;
  bool m_nonInteractive = false;
  bool m_barPointerSuppressed = false;
  bool m_barOverflowAllowed = true;
  float m_barBackgroundThickness = 1.0F;
  Node* m_barShell = nullptr;
  Box* m_hoverBox = nullptr;

private:
  friend class BarHover;
  std::function<void(PopupKind, bool)> m_attachedPopupCallback;
  std::optional<PopupKind> m_attachedPopup;
  void installGestureHandlers();
  bool bindingRepeatsEveryScrollStep(pollen::desktop::bar::Gesture gesture) const;
  // An enabled InputArea captures hover (and the highlight) even with no accepted buttons, so the
  // wrapper stays inert until something is actually bound to it.
  void updateGestureAreaEnabled() noexcept;
  void syncOuterHitTestVisible() noexcept;
  // The wrapper carries no geometry of its own; it mirrors the laid-out content: the
  // custom-label wrapper when one is active, otherwise root(), which widgets size in
  // doLayout() and hide in doUpdate() (hide_when_no_media, hide_when_off, ...).
  void syncOuterFromRoot() noexcept;
  bool hasOwnContent() const;
  void measureEditPlaceholder(Renderer& renderer);
  void layoutCustomLabel(Renderer& renderer, float containerWidth, float containerHeight);
  // With the shared `show_glyph` option off, hides the widget's icon glyphs wherever they sit
  // in the subtree. Only Glyph-class nodes are affected; image content (tray, dock, media
  // artwork) is not. Runs at setRoot() and after every layout; typed `show_glyph` handlers
  // (sysmon, keyboard_layout) also consume the key, and this walk applies on top, idempotently.
  void applyCommonGlyphVisibility();
  static void hideGlyphNodes(Node& node);

  // m_outer owns m_innerRoot until releaseRoot() hands it to the bar.
  std::unique_ptr<Node> m_outer;
  Node* m_outerPtr = nullptr;
  Node* m_innerRoot = nullptr;
  Node* m_customLabelWrapper = nullptr;
  Label* m_customLabel = nullptr;
  Glyph* m_editPlaceholder = nullptr;
  bool m_customLabelHandled = false;
  InputArea* m_gestureArea = nullptr;
  // The widget's own root area and what it claimed before any binding was applied.
  InputArea* m_innerArea = nullptr;
  std::uint32_t m_innerBaseButtons = 0;
  std::uint32_t m_innerBaseScrollDirections = 0;
  pollen::desktop::bar::WidgetActionBindings m_gestureBindings;
  pollen::desktop::bar::ScrollRepeatMode m_scrollRepeatMode = pollen::desktop::bar::ScrollRepeatMode::Auto;
  const pollen::desktop::bar::WidgetActionDispatcher* m_actionDispatcher = nullptr;
  IpcInvocationContext m_actionContext;
  bool m_peekEnabled = false;
  float m_peekDelayMs = 0.0F;
  bool m_peekExpanded = false;
  float m_peekProgress = 0.0F;
  AnimationManager::Id m_peekAnimId = 0;
};
