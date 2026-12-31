#include "shell/panel/open_panel.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "core/deferred_call.h"
#include "core/input/key_chord.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "render/animation/motion_service.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "shell/panel/panel.h"
#include "shell/panel/panel_backdrop.h"
#include "shell/panel/panel_bar_hooks.h"
#include "shell/panel/panel_open_request.h"
#include "shell/panel/panel_policy.h"
#include "shell/panel/panel_resize.h"
#include "shell/panel/panel_surface_style.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/wayland/layer_shell.h"
#include "ui/builders.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog("panel");
  constexpr auto kKeyboardRelaxDelay = std::chrono::milliseconds(100);

} // namespace

OpenPanel::OpenPanel(
    Context context, std::string id, Panel& panel, const PanelOpenRequest& request, std::string sourceBar,
    std::span<const panel_placement::BarSlot> bars, float inheritedShade
)
    : m_context(std::move(context)), m_id(std::move(id)), m_panel(panel), m_output(request.output),
      m_sourceBar(std::move(sourceBar)), m_pendingOpenContext(request.context), m_clickShield(m_context.wayland),
      m_card(m_animations, [this] { onCardMoved(); }, [this] { refresh(); }), m_shadeFrom(inheritedShade) {
  const auto& config = m_context.config.config();
  m_panel.setContentScale(shell::panel_surface::contentScale(&m_context.config), m_context.renderContext.textScale());
  m_panel.setPendingOpenContext(request.context);
  const std::string_view opener = request.sourceBarName.empty() ? std::string_view(m_sourceBar) : request.sourceBarName;
  const auto origin = std::ranges::find(bars, opener, [](const auto& slot) { return slot.config->name; });
  m_panel.prepareForBar(origin == bars.end() ? nullptr : origin->config, m_output);

  const PanelPlacement panelPlacement = m_panel.panelPlacement();
  // Fill sizing is floating-only (see Panel::fillsWidth): every other placement sizes the
  // surface from the panel's preferred extent.
  const bool floatingPlacement = panelPlacement == PanelPlacement::Floating;
  const bool fillWidth = m_panel.fillsWidth() && floatingPlacement;
  const bool fillHeight = m_panel.fillsHeight() && floatingPlacement;
  if (!floatingPlacement && (m_panel.fillsWidth() || m_panel.fillsHeight())) {
    kLog.warn(
        "panel manager: \"{}\" uses fill sizing, which only applies to floating placement; opening at its preferred "
        "size",
        m_id
    );
  }
  m_card.setOptions({
      // A filled axis is sized by the compositor, so it cannot also follow the content.
      .fitContent = !fillHeight && (m_panel.fitsContentHeight() || m_panel.fittedCardSize().has_value()),
      .fillWidth = fillWidth,
      .fillHeight = fillHeight,
  });
  m_placementRequest = {
      .placement = panelPlacement,
      .position = panel_policy::position(config, m_id, m_panel),
      .sourceBar = m_sourceBar,
      .width = static_cast<int>(m_panel.preferredWidth()),
      .height = static_cast<int>(m_panel.preferredHeight()),
      .fillWidth = fillWidth,
      .fillHeight = fillHeight,
      .gap = config.shell.panel.floatingOffset,
      .radius = Style::scaledRadiusXl(m_panel.contentScale()),
  };
  if (request.hasAnchorPosition && panel_policy::opensNearClick(config, m_id, m_panel)) {
    m_placementRequest.anchor = {request.anchorX, request.anchorY};
  }
  measureOutput();
  const auto placement = panel_placement::resolve(m_placementRequest, bars);
  setPlacement(placement);
  m_hostBar = placement.hostBar;
  const auto& rect = placement.rect;
  m_card.setInitialSize(static_cast<float>(rect.width), static_cast<float>(rect.height));

  if (m_hostBar.empty()) {
    m_layer = unhostedLayer(bars);
  } else {
    const auto host = std::ranges::find(bars, m_hostBar, [](const auto& bar) { return bar.config->name; });
    m_layer = panel_policy::attachedLayer(host->config->layer);
  }
  const auto keyboard = m_panel.keyboardMode();
  m_dismissOutside = m_panel.dismissOnOutsideClick() && keyboard != LayerShellKeyboard::None;

  m_surface = std::make_unique<LayerSurface>(
      m_context.wayland,
      LayerSurfaceConfig{
          .nameSpace = m_reveal.attached() ? "pollen-attached-panel" : "pollen-panel",
          .layer = m_layer,
          .anchor = placement.anchor,
          // The compositor sizes a filled axis, subtracting bars and other clients.
          .width = fillWidth ? 0 : static_cast<std::uint32_t>(rect.width),
          .height = fillHeight ? 0 : static_cast<std::uint32_t>(rect.height),
          .exclusiveZone = placement.exclusiveZone,
          .marginTop = placement.marginTop,
          .marginRight = placement.marginRight,
          .marginBottom = placement.marginBottom,
          .marginLeft = placement.marginLeft,
          .keyboard = panel_policy::keyboardPlan(keyboard, m_reveal.attached()).initial,
          .defaultWidth = static_cast<std::uint32_t>(rect.width),
          .defaultHeight = static_cast<std::uint32_t>(rect.height),
      }
  );
  m_surface->setRenderContext(&m_context.renderContext);
  m_surface->setConfigureCallback([this](std::uint32_t /*width*/, std::uint32_t /*height*/) {
    m_surface->requestLayout();
  });
  m_surface->setPrepareFrameCallback([this](bool needsUpdate, bool needsLayout) {
    prepareFrame(needsUpdate, needsLayout);
  });
  m_surface->setFrameTickCallback([this](float deltaMs) {
    startAttachedOpenAnimation();
    m_context.renderContext.makeCurrent(m_surface->renderTarget());
    m_panel.onFrameTick(deltaMs, m_surface->renderTarget().renderer());
  });
  m_surface->setAnimationManager(&m_animations);
}

OpenPanel::~OpenPanel() = default;

bool OpenPanel::show() {
  // The replaced panel's close() may have cleared the shade. Put it back before anything can commit that.
  updateBackdrop();
  if (!m_hostBar.empty()) {
    // Promote an Auto host bar before either surface commits, so the bar and its
    // attached panel enter the Overlay layer together.
    m_context.bars.setPanelOpen(m_output, m_hostBar, true);
  }
  // Keep the input-only shield out of the material group's stacking interval.
  if (m_dismissOutside && !m_reveal.attached()) {
    activateClickShield();
  }

  if (!m_surface->initialize(m_output)) {
    kLog.warn("panel manager: failed to initialize surface for panel \"{}\"", m_id);
    m_clickShield.deactivate();
    m_context.backdrop.apply(m_output, 0.0F);
    if (!m_hostBar.empty()) {
      m_context.bars.setPanelOpen(m_output, m_hostBar, false);
    }
    return false;
  }

  if (m_dismissOutside) {
    if (m_reveal.attached()) {
      activateClickShield();
    }
    m_clickShield.setPanelInputRect(m_output, m_card.outputRect());
  }
  m_surface->setInputRegion({InputRect::fromLayout(m_card.shownRect())});
  m_surface->requestRedraw();
  if (const auto plan = panel_policy::keyboardPlan(m_panel.keyboardMode(), m_reveal.attached()); plan.relaxed) {
    m_keyboardRelaxTimer.start(kKeyboardRelaxDelay, [this, relaxed = *plan.relaxed] {
      if (!closing()) {
        m_surface->setKeyboardInteractivity(relaxed);
      }
    });
  }
  return true;
}

void OpenPanel::measureOutput() {
  const auto& output = *m_context.wayland.outputs().find(m_output);
  m_placementRequest.outputWidth = output.effectiveLogicalWidth();
  m_placementRequest.outputHeight = output.effectiveLogicalHeight();
  m_placementRequest.frame =
      pollen::desktop::config::resolveScreenFrameThickness(m_context.config.config().shell.screenFrame, output);
}

void OpenPanel::setPlacement(const panel_placement::Placement& placement) {
  m_card.setPlacement(placement);
  m_reveal.setEdge(
      placement.attached() ? std::optional(attached_panel::revealDirection(placement.edge)) : std::nullopt
  );
}

LayerShellLayer OpenPanel::unhostedLayer(std::span<const panel_placement::BarSlot> bars) const {
  // The compositor draws one backing per layer, so only a panel on the screen frame's layer blends into it. A
  // fullscreen window or an Overlay bar would cover the panel there.
  const bool joinsFrame = m_reveal.attached()
      && m_placementRequest.frame > 0
      && !m_context.fullscreenShown(m_output)
      && std::ranges::none_of(bars, [](const auto& bar) { return bar.layer == LayerShellLayer::Overlay; });
  return joinsFrame ? LayerShellLayer::Top : panel_policy::floatingLayer(m_context.config.config(), m_id, m_panel);
}

void OpenPanel::setLayer(LayerShellLayer layer) {
  if (layer != m_layer) {
    m_surface->setLayer(layer);
    m_layer = layer;
  }
}

LayerSurface* OpenPanel::hostSurface() const {
  return m_hostBar.empty() ? nullptr : m_context.bars.hostSurface(m_output, m_hostBar);
}

void OpenPanel::activateClickShield() {
  std::vector<wl_output*> outputs;
  outputs.reserve(m_context.wayland.outputs().size());
  for (const auto& wlOutput : m_context.wayland.outputs()) {
    if (wlOutput.output != nullptr) {
      outputs.push_back(wlOutput.output);
    }
  }
  m_clickShield.activate(outputs, m_context.bars.surfaceRects);
}

void OpenPanel::restoreInput() {
  const auto plan = panel_policy::keyboardPlan(m_panel.keyboardMode(), m_reveal.attached());
  m_keyboardRelaxTimer.stop();
  m_surface->setKeyboardInteractivity(plan.relaxed.value_or(plan.initial));
  if (m_dismissOutside) {
    activateClickShield();
  }
  m_card.resize(m_card.rect().width, m_card.rect().height);
}

bool OpenPanel::animateClose() {
  // Drop the click shield as soon as close starts.
  // During the close animation we want clicks on apps to behave normally.
  m_clickShield.deactivate();
  if (m_attachedOpenAnimationPending
      || !MotionService::instance().enabled()
      || m_sceneRoot == nullptr
      || !m_panel.wantsCloseAnimation()) {
    return false;
  }
  m_closing = std::make_shared<int>(0);
  m_shadeFrom = 0.0F;
  m_input.stashTabFocus();
  m_input.setSceneRoot(nullptr);
  animateReveal();
  m_surface->requestRedraw();
  return true;
}

bool OpenPanel::leave(bool handOverShade) {
  if (!closing() && !animateClose()) {
    return false;
  }
  giveUpInput(handOverShade);
  return true;
}

bool OpenPanel::replacesInPlace(const OpenPanel& previous) const {
  const auto a = m_card.outputRect(), b = previous.m_card.outputRect();
  return MotionService::instance().enabled()
      && previous.m_sceneRoot
      && !previous.m_attachedOpenAnimationPending
      && previous.m_output == m_output
      && !m_hostBar.empty()
      && previous.m_hostBar == m_hostBar
      && previous.m_panel.hasDecoration()
      && m_panel.hasDecoration()
      && a.x < b.x + b.width
      && b.x < a.x + a.width
      && a.y < b.y + b.height
      && b.y < a.y + a.height;
}

void OpenPanel::waitForHandOver() {
  m_waitingForHandOver = true;
  m_clickShield.deactivate();
  m_closing.reset();
  m_animations.cancelAll();
  m_input.setSceneRoot(nullptr);
  giveUpInput(true);
}

PanelCard::Previous OpenPanel::handOver(const RenderTarget& target) const {
  return m_card.handOver(
      m_reveal.revealed(m_card.shownRect()), m_context.renderContext.snapshot(target, m_card.content())
  );
}

void OpenPanel::giveUpInput(bool handOverShade) {
  m_left = true;
  if (!m_hostBar.empty()) {
    m_context.bars.reveal(m_output, m_hostBar); // It may have been following this panel.
  }
  m_shadeHandedOver = handOverShade;
  m_keyboardRelaxTimer.stop();
  closeSelectDropdown();
  TooltipManager::instance().forceDestroy();
  m_context.closeContextMenu();
  // The content reaches its host through PanelManager, which now means the other panel.
  m_surface->setPrepareFrameCallback({});
  m_surface->setFrameTickCallback({});
  m_surface->setInputRegion({});
  // Keep the keyboard until this surface goes. Otherwise a window gets the focus before the other panel can take it.
}

void OpenPanel::takeKeyboard() {
  m_keyboardRelaxTimer.stop();
  if (const auto plan = panel_policy::keyboardPlan(m_panel.keyboardMode(), m_reveal.attached()); plan.relaxed) {
    m_surface->setKeyboardInteractivity(*plan.relaxed);
  }
}

bool OpenPanel::canReopen(const PanelOpenRequest& request, std::string_view sourceBar) const {
  const auto sameAnchor = [&] {
    if (!panel_policy::opensNearClick(m_context.config.config(), m_id, m_panel)) {
      return true;
    }
    if (!request.hasAnchorPosition) {
      return !m_card.clickX() && !m_card.clickY();
    }
    return m_card.clickX() == request.anchorX || m_card.clickY() == request.anchorY;
  };
  return closing()
      && request.output == m_output
      && sourceBar == m_sourceBar
      && sameAnchor()
      && (request.context.empty() || m_panel.isContextActive(request.context));
}

void OpenPanel::reopen() {
  m_closing.reset();
  m_input.setSceneRoot(m_sceneRoot.get());
  m_input.restoreStashedTabFocus();
  if (!m_input.focusedArea()) {
    m_input.setFocus(m_panel.initialFocusArea());
  }
  restoreInput();
  animateReveal();
  m_surface->requestRedraw();
}

bool OpenPanel::clearForCapture() {
  m_closing = std::make_shared<int>(0);
  m_clearedForCapture = true;
  m_attachedOpenAnimationPending = false;
  m_clickShield.deactivate();
  m_input.setSceneRoot(nullptr);
  TooltipManager::instance().forceDestroy();
  m_context.closeContextMenu();
  m_animations.cancelAll();
  m_keyboardRelaxTimer.stop();
  m_surface->setPrepareFrameCallback({});
  m_surface->setFrameTickCallback({});
  m_surface->setUpdateCallback({});
  m_surface->setSceneRoot(nullptr);
  m_paletteConn = {};
  m_surface->clearMaterial();
  updateBackdrop();
  m_surface->setOpaque(false);
  m_surface->setInputRegion({});
  m_surface->discardPendingFrameCallback();

  if (!m_captureClear.start(m_surface->wlSurface(), [this, closing = std::weak_ptr(m_closing)] {
        if (!closing.expired()) {
          m_context.closeFinished(*this);
        }
      })) {
    kLog.warn("could not wait for the panel's clear frame; closing before capture");
    return false;
  }

  // The caller defers this handoff out of input dispatch. Submit the clear buffer
  // now so no intervening state-only commit can claim its frame callback.
  m_surface->renderNow();
  return true;
}

void OpenPanel::close() {
  m_captureClear.cancel();
  m_clickShield.deactivate();
  m_keyboardRelaxTimer.stop();
  m_animations.cancelAll();
  m_closing.reset();
  m_pointerInside = false;
  m_attachedPopupCount = 0;
  m_input.setSceneRoot(nullptr);
  // Hover leave only fades tooltips asynchronously. Destroy them (and any
  // open context menu) before the layer surface: xdg_popup must die first.
  TooltipManager::instance().restoreBarTooltipsForPanel(m_id);
  if (!m_left) {
    TooltipManager::instance().forceDestroy();
    m_context.closeContextMenu();
  }
  m_panel.onClose();
  m_panel.setAnimationManager(nullptr);
  m_paletteConn = {};
  if (!m_shadeHandedOver) {
    m_context.backdrop.apply(m_output, 0.0F);
  }
  m_selectPopup.reset();
  m_sceneRoot.reset();
  m_surface.reset();
}

bool OpenPanel::transitionActive() const noexcept {
  return closing() || m_attachedOpenAnimationPending || m_reveal.progress() * m_card.morphProgress() < 0.999F;
}

std::optional<LayerPopupParentContext> OpenPanel::popupParentContext() const {
  const std::uint32_t width = m_surface->width();
  const std::uint32_t height = m_surface->height();
  zwlr_layer_surface_v1* layerSurface = m_surface->layerSurface();
  if (layerSurface == nullptr || width == 0 || height == 0) {
    return std::nullopt;
  }
  return LayerPopupParentContext{
      .surface = m_surface->wlSurface(),
      .attach = LayerShell::popupAttach(layerSurface),
      .output = m_output,
      .width = width,
      .height = height,
  };
}

bool OpenPanel::onPointerEvent(const PointerEvent& event) {
  const bool ignorePointer = m_panel.ignorePointerEvent();

  if (selectDropdownOpen()) {
    const bool onSelect = (event.surface != nullptr && event.surface == m_selectPopup->wlSurface());
    if (ignorePointer && onSelect) {
      return true;
    }
    if (m_selectPopup->onPointerEvent(event)) {
      return true;
    }
    if (event.type == PointerEvent::Type::Button && event.pressed) {
      m_selectPopup->closeSelectDropdown();
      return true;
    }
  }

  if (m_attachedPopupCount > 0) {
    if (event.surface == m_surface->wlSurface()) {
      if (event.type == PointerEvent::Type::Enter) {
        m_pointerInside = true;
      } else if (event.type == PointerEvent::Type::Leave) {
        m_pointerInside = false;
      }
    }
    return false;
  }

  switch (event.type) {
  case PointerEvent::Type::Enter: {
    if (event.surface == m_surface->wlSurface()) {
      m_pointerInside = true;
      if (!ignorePointer) {
        m_input.pointerEnter(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
      }
    }
    break;
  }
  case PointerEvent::Type::Leave: {
    if (event.surface == m_surface->wlSurface()) {
      m_pointerInside = false;
      if (!ignorePointer) {
        m_input.pointerLeave();
      }
    }
    break;
  }
  case PointerEvent::Type::Motion: {
    if (!m_pointerInside || ignorePointer) {
      return false;
    }
    m_input.pointerMotion(static_cast<float>(event.sx), static_cast<float>(event.sy), 0);
    break;
  }
  case PointerEvent::Type::Button: {
    if (!ignorePointer && !closing() && m_panel.handleGlobalButton(event.button, event.pressed)) {
      return true;
    }
    if (!m_pointerInside) {
      if (event.pressed) {
        m_context.dismiss();
      }
      return false;
    }
    if (ignorePointer) {
      return true;
    }
    if (event.pressed
        && event.surface == m_surface->wlSurface()
        && m_input.hoveredArea() == nullptr
        && m_panel.dismissTransientUi()) {
      refresh();
      return true;
    }
    m_input.pointerButton(
        static_cast<float>(event.sx), static_cast<float>(event.sy), event.button, event.pressed, event.serial,
        event.time, event.touch
    );
    break;
  }
  case PointerEvent::Type::Axis: {
    if (!m_pointerInside || ignorePointer) {
      return false;
    }
    m_input.pointerAxis(
        static_cast<float>(event.sx), static_cast<float>(event.sy), event.axis, event.axisSource, event.axisValue,
        event.axisDiscrete, event.axisValue120, event.axisLines
    );
    break;
  }
  }

  // The event may have closed the panel, and the Panel may be unregistered since.
  if (m_sceneRoot != nullptr) {
    requestDirtyFrame(m_panel.deferPointerRelayout());
  }

  return m_pointerInside;
}

bool OpenPanel::onKeyboardEvent(const KeyboardEvent& event) {
  if (closing()) {
    return false;
  }

  // Gate on compositor focus: route keys only when the surface owning this panel
  // input is the one the compositor reports as keyboard-focused.
  wl_surface* const kbSurface = m_context.wayland.lastKeyboardSurface();
  const bool onPanel = kbSurface == m_surface->wlSurface();
  const bool onSelectPopup = selectDropdownOpen() && kbSurface == m_selectPopup->wlSurface();
  if (!onPanel && !onSelectPopup) {
    return false;
  }

  if (selectDropdownOpen()) {
    m_selectPopup->onKeyboardEvent(event);
    return true;
  }

  if (event.pressed && KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
    if (m_panel.handleGlobalKey(event.sym, event.modifiers, event.pressed, event.preedit, event.repeat)) {
      requestDirtyFrame();
      return true;
    }
    if (m_panel.dismissTransientUi()) {
      requestDirtyFrame();
      return true;
    }
    m_context.dismiss();
    return true;
  }

  // A focused text input owns plain printable keys; the panel's global key
  // handler must not claim them (Space is a Validate chord but must type a space).
  const InputArea* const focusedArea = m_input.focusedArea();
  const bool textInputFocused = focusedArea != nullptr && focusedArea->textInputClient() != nullptr;
  const bool reserveForTextInput =
      event.pressed && textInputFocused && isPlainPrintableKey(event.utf32, event.modifiers, event.preedit);

  if (!reserveForTextInput
      && m_panel.handleGlobalKey(event.sym, event.modifiers, event.pressed, event.preedit, event.repeat)) {
    requestDirtyFrame();
    return true;
  }

  m_input.keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
  requestDirtyFrame();
  return true;
}

void OpenPanel::onKeyboardFocusLost(wl_surface* surface) {
  if (surface == m_surface->wlSurface() || (selectDropdownOpen() && surface == m_selectPopup->wlSurface())) {
    m_panel.onKeyboardFocusLost();
  }
}

void OpenPanel::refreshPlacement(std::span<const panel_placement::BarSlot> bars) {
  const auto* output = m_context.wayland.outputs().find(m_output);
  if (!output || !output->hasUsableGeometry()) {
    return;
  }
  measureOutput();
  const auto placement = panel_placement::resolve(m_placementRequest, bars);
  // Follow the original host only. A panel does not jump to another bar while it is open.
  if (placement.attached() != m_reveal.attached() || placement.hostBar != m_hostBar) {
    return;
  }
  setPlacement(placement);
  const auto& rect = placement.rect;
  m_surface->setAnchorAndSize(
      placement.anchor, m_placementRequest.fillWidth ? 0U : static_cast<std::uint32_t>(rect.width),
      m_placementRequest.fillHeight ? 0U : static_cast<std::uint32_t>(rect.height)
  );
  m_surface->setMargins(placement.marginTop, placement.marginRight, placement.marginBottom, placement.marginLeft);
  auto cardWidth = static_cast<float>(rect.width);
  auto cardHeight = static_cast<float>(rect.height);
  if (m_card.fitsContent()) {
    cardWidth = std::min(cardWidth, m_card.rect().width);
    cardHeight = std::min(cardHeight, m_card.rect().height);
  }
  m_card.resize(cardWidth, cardHeight);
}

void OpenPanel::requestLayout() {
  const float scale = m_context.renderContext.textScale();
  if (m_panel.textScale() != scale && !m_clearedForCapture && !closing()) {
    m_panel.setContentScale(m_panel.contentScale(), scale);
    const int width = static_cast<int>(m_panel.preferredWidth());
    const int height = static_cast<int>(m_panel.preferredHeight());
    if (width != m_placementRequest.width || height != m_placementRequest.height) {
      m_placementRequest.width = width;
      m_placementRequest.height = height;
      refreshPlacement(m_context.bars.slots(m_output));
    }
  }
  m_surface->requestLayout();
}

void OpenPanel::onConfigReloaded() {
  if (m_clearedForCapture) {
    return; // The panel is about to go, and restyling it would put its material back in the capture.
  }
  const auto bars = m_context.bars.slots(m_output);
  if (m_reveal.attached()) {
    const auto host = std::ranges::find(bars, m_hostBar, [](const auto& bar) { return bar.config->name; });
    if (host != bars.end()) {
      // The reload may have replaced the bar's surface.
      m_context.bars.setPanelOpen(m_output, m_hostBar, true);
      setLayer(panel_policy::attachedLayer(host->config->layer));
    }
    refreshPlacement(bars);
  } else {
    m_detachedBackgroundOpacity = detachedBackgroundOpacity();
    applyReveal();
  }
  if (m_hostBar.empty()) {
    // refreshPlacement() has measured the reloaded frame.
    setLayer(unhostedLayer(bars));
  }
  updateCardOpacity();
  m_surface->requestUpdate();
  m_surface->requestRedraw();
}

void OpenPanel::onBarRevealSettled(wl_output* output, std::string_view barName) {
  if (!m_reveal.attached() || m_output != output || closing() || m_hostBar != barName) {
    return;
  }
  if (m_attachedOpenAnimationPending) {
    startAttachedOpenAnimation();
    m_surface->requestFrameTick();
  } else {
    // The same output and bar name may now refer to a newly configured surface.
    applyReveal();
  }
}

void OpenPanel::onBarLayerChanged(wl_output* output, std::string_view barName, std::string_view layerPolicy) {
  if (m_reveal.attached() && m_output == output && m_hostBar == barName) {
    setLayer(panel_policy::attachedLayer(layerPolicy));
  }
}

void OpenPanel::refresh() {
  if (!m_panel.deferExternalRefresh()) {
    m_surface->requestUpdate();
  }
}

float OpenPanel::shade() const noexcept {
  if (m_clearedForCapture) {
    return 0.0F;
  }
  const float shown = closing() ? m_reveal.progress() : m_reveal.progress() * m_card.morphProgress();
  return std::lerp(m_shadeFrom, 1.0F, shown);
}

void OpenPanel::updateBackdrop() {
  if (!m_shadeHandedOver) {
    m_context.backdrop.apply(m_output, shade());
  }
}

void OpenPanel::focusArea(InputArea* area) {
  if (m_sceneRoot != nullptr) {
    m_input.setFocus(area);
  }
}

bool OpenPanel::selectDropdownOpen() const { return m_selectPopup != nullptr && m_selectPopup->isSelectDropdownOpen(); }

void OpenPanel::closeSelectDropdown() {
  if (selectDropdownOpen()) {
    m_selectPopup->closeSelectDropdown();
  }
}

void OpenPanel::beginAttachedPopup() {
  ++m_attachedPopupCount;
  m_clickShield.setAttachedPopupOpen(true);
}

void OpenPanel::endAttachedPopup() {
  if (m_attachedPopupCount > 0) {
    --m_attachedPopupCount;
  }
  if (m_attachedPopupCount > 0) {
    return;
  }
  m_clickShield.setAttachedPopupOpen(false);
  m_pointerInside =
      m_context.wayland.hasPointerPosition() && m_context.wayland.lastPointerSurface() == m_surface->wlSurface();
  const bool ignorePointer = m_panel.ignorePointerEvent();
  if (m_pointerInside) {
    if (!ignorePointer) {
      m_input.pointerEnter(
          static_cast<float>(m_context.wayland.lastPointerX()), static_cast<float>(m_context.wayland.lastPointerY()),
          m_context.wayland.lastInputSerial()
      );
    }
  } else {
    if (!ignorePointer) {
      m_input.pointerLeave();
    }
  }
  m_surface->requestRedraw();
}

void OpenPanel::animateLayout(Node& owner, float from, float to, std::function<void(float)> apply) {
  if (m_layoutAnimation && m_layoutOwner == &owner && m_animations.retargetSpring(m_layoutAnimation, to)) {
    return;
  }
  m_animations.cancel(m_layoutAnimation);
  m_layoutOwner = &owner;
  m_layoutAnimation = m_animations.animateSpring(
      {from}, to, {kLayoutSpring.stiffness, 0.05},
      [this, apply = std::move(apply)](float value) {
        apply(value);
        m_animatedLayout = true;
        m_surface->requestLayout();
      },
      [this] {
        m_layoutAnimation = 0;
        m_layoutOwner = nullptr;
      },
      &owner
  );
}

void OpenPanel::prepareFrame(bool needsUpdate, bool needsLayout) {
  if (!m_context.renderContext.makeCurrent(m_surface->renderTarget())) {
    return;
  }
  Renderer& renderer = m_surface->renderTarget().renderer();

  const auto width = m_surface->width();
  const auto height = m_surface->height();

  // A data refresh can land on an animated layout frame. Don't snapshot or animate that frame twice.
  const bool animateUpdate = !std::exchange(m_animatedLayout, false) && needsUpdate;
  const bool needsSceneBuild = m_sceneRoot == nullptr
      || static_cast<std::uint32_t>(std::round(m_sceneRoot->width())) != width
      || static_cast<std::uint32_t>(std::round(m_sceneRoot->height())) != height;
  if (needsSceneBuild) {
    buildScene(width, height);
    return;
  }

  std::unique_ptr<Node> previous;
  if (needsUpdate) {
    if (animateUpdate && needsLayout && m_card.fitsContent()) {
      previous =
          panel_resize::beforeUpdate(m_context.renderContext, m_surface->renderTarget(), m_panel, m_card.content());
    }
    UiPhaseScope updatePhase(UiPhase::Update);
    m_panel.update(renderer);
  }
  if (needsLayout) {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    m_card.layout(renderer, animateUpdate, std::move(previous));
    syncPointerHover();
  }
  if (needsUpdate || needsLayout) {
    applyPendingFocus();
  }
}

void OpenPanel::buildScene(std::uint32_t width, std::uint32_t height) {
  uiAssertNotRendering("OpenPanel::buildScene");
  Renderer& renderer = m_surface->renderTarget().renderer();

  const auto w = static_cast<float>(width);
  const auto h = static_cast<float>(height);

  if (m_sceneRoot == nullptr) {
    m_sceneRoot = ui::node({});
    m_sceneRoot->setAnimationManager(&m_animations);
    m_selectPopup = std::make_unique<SelectDropdownPopup>(m_context.wayland, m_context.renderContext);
    m_selectPopup->setParent(LayerShell::popupAttach(m_surface->layerSurface()), m_surface->wlSurface(), m_output);
    m_sceneRoot->setPopupContext(m_selectPopup.get());
    m_sceneRoot->setSize(w, h);

    Node& sceneParent = m_reveal.mount(*m_sceneRoot);
    if (!m_reveal.attached()) {
      m_detachedBackgroundOpacity = detachedBackgroundOpacity();
    }

    if (m_panel.hasDecoration()) {
      m_paletteConn = paletteChanged().connect([this] { applyReveal(); });
    }

    // Create panel content inside a wrapper node for staggered fade-in
    auto contentWrapper = ui::node({});
    m_card.mount(m_panel, *m_sceneRoot, *contentWrapper);
    m_panel.setAnimationManager(&m_animations);
    updateCardOpacity();
    m_panel.create();
    m_panel.onOpen(m_pendingOpenContext);
    m_pendingOpenContext.clear();
    if (m_panel.root() != nullptr) {
      contentWrapper->addChild(m_panel.releaseRoot())->setPixelAligned(true);
    }
    sceneParent.addChild(std::move(contentWrapper));

    m_input.setSceneRoot(m_sceneRoot.get());
    m_input.setTextInputContext(m_surface->wlSurface(), m_context.wayland.textInputService());
    m_input.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
      m_context.wayland.setCursorShape(serial, shape);
    });
    m_input.setHoverChangeCallback([this](InputArea* /*old*/, InputArea* next) {
      if (m_surface != nullptr) {
        TooltipManager::instance().onHoverChange(next, m_surface->layerSurface(), m_output);
      }
    });
    m_input.setFocusChangeCallback([this](InputArea* /*old*/, InputArea* next) {
      if (m_sceneRoot != nullptr && next != nullptr) {
        m_panel.scrollFocusedInputIntoView(next);
      }
    });

    if (m_reveal.attached()) {
      m_attachedOpenAnimationPending = true;
    } else {
      animateReveal();
    }

    m_surface->setSceneRoot(m_sceneRoot.get());

    // Set initial keyboard focus if the panel requests it
    if (auto* focusArea = m_panel.initialFocusArea(); focusArea != nullptr) {
      m_input.setFocus(focusArea);
    }
  }

  m_sceneRoot->setSize(w, h);

  if (!m_reveal.attached()) {
    m_card.fitSurface(static_cast<int>(width), static_cast<int>(height));
    m_surface->setInputRegion({InputRect::fromLayout(m_card.shownRect())});
  }

  applyReveal();

  m_card.placeContent();
  {
    UiPhaseScope updatePhase(UiPhase::Update);
    m_panel.update(renderer);
  }
  {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    m_card.layout(renderer, true, nullptr);
  }
  applyPendingFocus();
  syncPointerHover();
}

void OpenPanel::applyPendingFocus() {
  if (auto* area = m_panel.takePendingFocusArea(); area != nullptr) {
    m_input.setFocus(area);
  }
}

void OpenPanel::syncPointerHover() {
  if (m_pointerInside && !m_panel.ignorePointerEvent()) {
    m_input.syncPointerHover();
  }
}

void OpenPanel::requestDirtyFrame(bool deferLayout) {
  if (m_sceneRoot == nullptr) {
    return;
  }
  if (m_sceneRoot->layoutDirty() && !deferLayout) {
    m_surface->requestLayout();
  } else if (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty()) {
    m_surface->requestRedraw();
  }
}

void OpenPanel::startAttachedOpenAnimation() {
  if (!m_attachedOpenAnimationPending || !m_sceneRoot || closing()) {
    return;
  }
  // The panel this one replaces no longer moves the bar, which finishes on its own.
  if (m_context.hostTaken(*this) && hostSurface() && !m_context.bars.settled(m_output, m_hostBar)) {
    return;
  }

  m_attachedOpenAnimationPending = false;
  const auto& target = m_surface->renderTarget();
  if (m_context.renderContext.makeCurrent(m_surface->renderTarget())) {
    if (auto previous = m_context.takeOver(target)) {
      m_reveal.skip();
      m_card.morphFrom(std::move(*previous));
      m_surface->requestRedraw();
      return;
    }
  }
  animateReveal();
}

void OpenPanel::moveBar() {
  if (!m_hostBar.empty() && !m_left) {
    m_context.bars.follow(m_output, m_hostBar, m_reveal.progress(), !closing());
  }
}

void OpenPanel::animateReveal() {
  moveBar();
  m_reveal.animate(
      m_animations, *m_sceneRoot, closing() ? 0.0F : 1.0F,
      [this] {
        moveBar();
        applyReveal();
      },
      [this] {
        if (closing()) {
          DeferredCall::callLater([this, closing = std::weak_ptr(m_closing)] {
            if (!closing.expired()) {
              m_context.closeFinished(*this);
            }
          });
        }
      }
  );
}

void OpenPanel::applyReveal() {
  if (!m_sceneRoot) {
    return;
  }
  updateBackdrop();
  // Bar recreation can replace the wl_surface without changing the output or bar name.
  const auto* host = hostSurface();
  m_reveal.apply({
      .root = *m_sceneRoot,
      .surface = *m_surface,
      .panel = m_panel,
      .config = m_context.config,
      .card = m_card.shownRect(),
      .backgroundOpacity = m_detachedBackgroundOpacity,
      .settledHost = host && m_context.bars.settled(m_output, m_hostBar) ? host : nullptr,
      .hostTaken = m_context.hostTaken(*this),
      .joinsBar = !m_hostBar.empty(),
      .slide = host ? m_context.bars.slide(m_output, m_hostBar) : std::nullopt,
  });
}

void OpenPanel::onCardMoved() {
  if (!m_left) {
    m_surface->setInputRegion({InputRect::fromLayout(m_card.shownRect())});
    if (m_dismissOutside) {
      m_clickShield.setPanelInputRect(m_output, m_card.outputRect());
    }
  }
  applyReveal();
}

float OpenPanel::detachedBackgroundOpacity() const noexcept {
  return m_panel.detachedBackgroundOpacityOverride().value_or(
      shell::panel_surface::backgroundOpacity(&m_context.config)
  );
}

void OpenPanel::updateCardOpacity() {
  const float opacity =
      m_reveal.attached() ? m_context.config.config().shell.material.backgroundOpacity : m_detachedBackgroundOpacity;
  m_panel.setPanelCardOpacity(shell::panel_surface::cardOpacity(&m_context.config, opacity));
}
