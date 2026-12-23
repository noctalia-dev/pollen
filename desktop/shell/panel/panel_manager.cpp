#include "shell/panel/panel_manager.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "core/deferred_call.h"
#include "core/input/key_chord.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "ipc/ipc_service.h"
#include "render/animation/motion_service.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "shell/panel/panel.h"
#include "shell/panel/panel_policy.h"
#include "shell/panel/panel_resize.h"
#include "shell/panel/panel_surface_style.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/wayland/layer_shell.h"
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "umbriel/compositor_platform.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <wayland-client-protocol.h>

PanelManager* PanelManager::s_instance = nullptr;

namespace {

  constexpr Logger kLog("panel");
  constexpr auto kKeyboardRelaxDelay = std::chrono::milliseconds(100);

} // namespace

PanelManager::PanelManager() : m_card(m_animations, [this] { onCardMoved(); }, [this] { refresh(); }) {
  s_instance = this;
}

PanelManager::~PanelManager() {
  deactivateOutsideClickHandlers();
  m_persistentHost.setPanelClosedCallback(nullptr);
  if (s_instance == this) {
    s_instance = nullptr;
  }
}

PanelManager& PanelManager::instance() { return *s_instance; }

PanelManager* PanelManager::current() noexcept { return s_instance; }

WaylandConnection* PanelManager::wayland() const noexcept {
  return m_platform != nullptr ? &m_platform->wayland() : nullptr;
}

void PanelManager::initialize(CompositorPlatform& platform, ConfigService* config, RenderContext* renderContext) {
  m_platform = &platform;
  m_config = config;
  m_renderContext = renderContext;
  m_clickShield.initialize(platform.wayland());
  m_backdrop.initialize(platform, *config, *renderContext);
  m_persistentHost.initialize(platform, config, renderContext);
}

void PanelManager::onOutputChange() {
  m_backdrop.onOutputChange();
  if (isOpen()) {
    updateBackdrop();
  }
}

void PanelManager::updateBackdrop() {
  m_backdrop.apply(m_output, m_externalDialogActive || m_afterCaptureClose ? 0.0F : m_reveal.progress());
}

void PanelManager::setOpenSettingsWindowCallback(std::function<void(const std::string&)> callback) {
  m_openSettingsWindow = std::move(callback);
}

void PanelManager::setCloseDesktopWidgetsEditorCallback(std::function<void()> callback) {
  m_closeDesktopWidgetsEditor = std::move(callback);
}

void PanelManager::openSettingsWindow(const std::string& page) {
  closePanel();
  m_openSettingsWindow(page);
}

void PanelManager::setClickShieldExcludeRectsProvider(std::function<std::vector<InputRect>(wl_output*)> provider) {
  m_clickShieldExcludeRectsProvider = std::move(provider);
}

void PanelManager::setPanelClosedCallback(std::function<void()> callback) {
  m_panelClosedCallback = std::move(callback);
  m_persistentHost.setPanelClosedCallback([this] {
    if (m_panelClosedCallback) {
      m_panelClosedCallback();
    }
  });
}

void PanelManager::setPanelOpenedCallback(std::function<void()> callback) {
  m_panelOpenedCallback = std::move(callback);
}

void PanelManager::setPanelHostProvider(std::function<LayerSurface*(wl_output*, std::string_view)> callback) {
  m_panelHostProvider = std::move(callback);
}

void PanelManager::setBarSlotsProvider(std::function<std::vector<panel_placement::BarSlot>(wl_output*)> provider) {
  m_barSlotsProvider = std::move(provider);
}

void PanelManager::setAttachedPanelStateCallback(std::function<void(wl_output*, std::string_view, bool)> callback) {
  m_attachedPanelStateCallback = std::move(callback);
}

void PanelManager::setAttachedPanelBarSettledCallback(std::function<bool(wl_output*, std::string_view)> callback) {
  m_attachedPanelBarSettledCallback = std::move(callback);
}

void PanelManager::onAttachedBarRevealSettled(wl_output* output, std::string_view barName) {
  if (!isAttachedOpen() || m_output != output || m_closing || m_hostBarName != barName) {
    return;
  }
  if (m_attachedOpenAnimationPending) {
    startAttachedOpenAnimation();
    requestFrameTick();
  } else {
    // The same output and bar name may now refer to a newly configured surface.
    applyReveal();
  }
}

void PanelManager::onAttachedBarLayerChanged(
    wl_output* output, std::string_view barName, std::string_view layerPolicy
) {
  if (!isAttachedOpen() || m_output != output || m_layerSurface == nullptr || m_hostBarName != barName) {
    return;
  }
  const LayerShellLayer layer = panel_policy::attachedLayer(layerPolicy);
  if (layer == m_panelLayer) {
    return;
  }
  m_layerSurface->setLayer(layer);
  m_panelLayer = layer;
}

void PanelManager::registerPanel(const std::string& id, std::unique_ptr<Panel> content) {
  if (content != nullptr && content->isPersistent()) {
    m_persistentHost.registerPanel(id, std::move(content));
    return;
  }
  m_panels[id] = std::move(content);
}

void PanelManager::unregisterPanel(const std::string& id) {
  if (m_persistentHost.hasPanel(id)) {
    m_persistentHost.unregisterPanel(id);
    return;
  }
  auto it = m_panels.find(id);
  if (it == m_panels.end()) {
    return;
  }
  if (isOpenPanel(id)) {
    if (m_inTransition) {
      // initialize() is still on the stack and destroyPanel would free its surface: keep the
      // panel alive and destroy it from the main loop once the open has returned.
      m_retiredActivePanel = std::move(it->second);
      m_panels.erase(it);
      DeferredCall::callLater([this] {
        if (m_activePanel != nullptr && m_activePanel == m_retiredActivePanel.get()) {
          ++m_destroyGeneration;
          destroyPanel();
        }
        m_retiredActivePanel.reset();
      });
      return;
    }
    // A closing panel is still read by its close animation: destroy it now and cancel
    // the pending deferred destroy.
    ++m_destroyGeneration;
    destroyPanel();
  }
  m_panels.erase(it);
}

void PanelManager::openPanel(const std::string& panelId, PanelOpenRequest request) {
  if (m_inTransition || m_afterCaptureClose) {
    return;
  }

  if (request.output == nullptr && m_platform != nullptr) {
    request.output = m_platform->preferredInteractiveOutput();
    if (request.output == nullptr) {
      return; // no usable output at all, so nothing to open on.
    }
  }

  // Persistent panels live in their own host: opening one must leave the active
  // panel (and any other persistent panel) alone.
  if (m_persistentHost.hasPanel(panelId)) {
    m_persistentHost.open(panelId, request.output, request.context, m_barSlotsProvider(request.output));
    return;
  }

  // Keep the initial click anchor and history when another widget on this bar changes the view.
  const bool sameBar = request.output == m_output && request.sourceBarName == m_sourceBarName;
  if (panelId == "control-center" && sameBar && !m_closing && isOpenPanel(panelId)) {
    m_activePanel->onOpen(request.context);
    refresh();
    return;
  }

  if (m_closeDesktopWidgetsEditor) {
    m_closeDesktopWidgetsEditor();
  }

  const auto bars = m_barSlotsProvider(request.output);
  const auto& config = m_config->config();
  std::string sourceBar =
      panel_placement::sourceBar(bars, config.widgets, panelId, config.shell.panelAnchorBar, request.sourceBarName);
  const auto sameAnchor = [&] {
    if (!panel_policy::opensNearClick(m_config->config(), panelId, *m_activePanel)) {
      return true;
    }
    if (!request.hasAnchorPosition) {
      return !m_card.clickX() && !m_card.clickY();
    }
    return m_card.clickX() == request.anchorX || m_card.clickY() == request.anchorY;
  };
  if (m_closing
      && isOpenPanel(panelId)
      && !m_externalDialogActive
      && request.output == m_output
      && sourceBar == m_sourceBarName
      && sameAnchor()
      && (request.context.empty() || m_activePanel->isContextActive(request.context))) {
    // A close can already have queued destruction for the next event-loop turn.
    ++m_destroyGeneration;
    m_closing = false;
    m_inputDispatcher.setSceneRoot(m_sceneRoot.get());
    m_inputDispatcher.restoreStashedTabFocus();
    if (!m_inputDispatcher.focusedArea()) {
      m_inputDispatcher.setFocus(m_activePanel->initialFocusArea());
    }
    restorePanelInput();
    animateReveal();
    m_surface->requestRedraw();
    return;
  }

  // A different panel or placement needs a new surface.
  if (isOpen() || m_closing) {
    ++m_destroyGeneration;
    m_closing = false;
    destroyPanel();
  }

  auto it = m_panels.find(panelId);
  if (it == m_panels.end()) {
    kLog.warn("panel manager: unknown panel \"{}\"", panelId);
    return;
  }
  const auto* output = m_platform->findOutputByWl(request.output);
  if (output == nullptr || !output->hasUsableGeometry()) {
    kLog.warn("panel manager: no usable output for panel \"{}\"", panelId);
    return;
  }

  m_activePanel = it->second.get();
  m_activePanelId = panelId;
  m_activePanel->setContentScale(shell::panel_surface::contentScale(m_config));
  m_pendingOpenContext = std::string(request.context);
  m_activePanel->setPendingOpenContext(request.context);

  m_output = request.output;
  m_sourceBarName = std::move(sourceBar);
  const PanelPlacement activePlacement = m_activePanel->panelPlacement();
  // Fill sizing is floating-only (see Panel::fillsWidth): every other placement sizes the
  // surface from the panel's preferred extent.
  const bool floatingPlacement = activePlacement == PanelPlacement::Floating;
  const bool fillWidth = m_activePanel->fillsWidth() && floatingPlacement;
  const bool fillHeight = m_activePanel->fillsHeight() && floatingPlacement;
  if (!floatingPlacement && (m_activePanel->fillsWidth() || m_activePanel->fillsHeight())) {
    kLog.warn(
        "panel manager: \"{}\" uses fill sizing, which only applies to floating placement; opening at its preferred "
        "size",
        panelId
    );
  }
  m_card.open({
      // A filled axis is sized by the compositor, so it cannot also follow the content.
      .fitContent = !fillHeight && (m_activePanel->fitsContentHeight() || m_activePanel->fittedCardSize().has_value()),
      .fillWidth = fillWidth,
      .fillHeight = fillHeight,
  });
  m_placementRequest = {
      .placement = activePlacement,
      .position = panel_policy::position(m_config->config(), m_activePanelId, *m_activePanel),
      .sourceBar = m_sourceBarName,
      .width = static_cast<int>(m_activePanel->preferredWidth()),
      .height = static_cast<int>(m_activePanel->preferredHeight()),
      .fillWidth = fillWidth,
      .fillHeight = fillHeight,
      .gap = m_config->config().shell.panel.floatingOffset,
      .radius = Style::scaledRadiusXl(m_activePanel->contentScale()),
  };
  if (request.hasAnchorPosition && panel_policy::opensNearClick(m_config->config(), m_activePanelId, *m_activePanel)) {
    m_placementRequest.anchor = {request.anchorX, request.anchorY};
  }
  measureOutput();
  const auto placement = panel_placement::resolve(m_placementRequest, bars);
  m_card.setPlacement(placement);
  setRevealEdge(placement);
  m_hostBarName = placement.hostBar;
  const auto& rect = placement.rect;
  m_card.setInitialSize(static_cast<float>(rect.width), static_cast<float>(rect.height));

  m_panelLayer = panel_policy::floatingLayer(m_config->config(), m_activePanelId, *m_activePanel);
  if (!m_hostBarName.empty()) {
    const auto host = std::ranges::find(bars, m_hostBarName, [](const auto& bar) { return bar.config->name; });
    m_panelLayer = panel_policy::attachedLayer(host->config->layer);
    // Promote an Auto host bar before either surface commits, so the bar and its
    // attached panel enter the Overlay layer together.
    m_attachedPanelStateCallback(m_output, m_hostBarName, true);
  }

  const auto keyboard = m_activePanel->keyboardMode();
  const bool wantsOutsideDismiss = m_activePanel->dismissOnOutsideClick() && keyboard != LayerShellKeyboard::None;
  const auto keyboardPlan = panel_policy::keyboardPlan(keyboard, m_reveal.attached());
  // Keep the input-only shield out of the material group's stacking interval.
  if (wantsOutsideDismiss && !m_reveal.attached()) {
    activateClickShield();
  }

  auto surfaceConfig = LayerSurfaceConfig{
      .nameSpace = m_reveal.attached() ? "pollen-attached-panel" : "pollen-panel",
      .layer = m_panelLayer,
      .anchor = placement.anchor,
      // The compositor sizes a filled axis, subtracting bars and other clients.
      .width = fillWidth ? 0 : static_cast<std::uint32_t>(rect.width),
      .height = fillHeight ? 0 : static_cast<std::uint32_t>(rect.height),
      .exclusiveZone = placement.exclusiveZone,
      .marginTop = placement.marginTop,
      .marginRight = placement.marginRight,
      .marginBottom = placement.marginBottom,
      .marginLeft = placement.marginLeft,
      .keyboard = keyboardPlan.initial,
      .defaultWidth = static_cast<std::uint32_t>(rect.width),
      .defaultHeight = static_cast<std::uint32_t>(rect.height),
  };

  const auto configureSurfaceCallbacks = [this](Surface& surface) {
    surface.setRenderContext(m_renderContext);
    surface.setConfigureCallback([this](std::uint32_t /*width*/, std::uint32_t /*height*/) {
      if (m_surface != nullptr) {
        m_surface->requestLayout();
      }
    });
    surface.setPrepareFrameCallback([this](bool needsUpdate, bool needsLayout) {
      prepareFrame(needsUpdate, needsLayout);
    });
    surface.setFrameTickCallback([this, &surface](float deltaMs) {
      startAttachedOpenAnimation();
      if (m_activePanel == nullptr || m_renderContext == nullptr) {
        return;
      }
      m_renderContext->makeCurrent(surface.renderTarget());
      m_activePanel->onFrameTick(deltaMs, surface.renderTarget().renderer());
    });
    surface.setAnimationManager(&m_animations);
  };

  auto layerSurface = std::make_unique<LayerSurface>(m_platform->wayland(), std::move(surfaceConfig));
  m_layerSurface = layerSurface.get();
  m_surface = std::move(layerSurface);
  configureSurfaceCallbacks(*m_surface);

  // Guard against re-entrancy: initialize can process queued Wayland events.
  m_inTransition = true;
  const bool ok = m_layerSurface->initialize(m_output);
  m_inTransition = false;

  if (!ok) {
    kLog.warn("panel manager: failed to initialize surface for panel \"{}\"", panelId);
    deactivateOutsideClickHandlers();
    if (!m_hostBarName.empty()) {
      m_attachedPanelStateCallback(m_output, m_hostBarName, false);
    }
    resetPanelState();
    return;
  }

  if (wantsOutsideDismiss) {
    if (m_reveal.attached()) {
      activateClickShield();
    }
    m_panelOutputInputRect = rect;
    m_clickShield.setPanelInputRect(m_output, rect);
  }
  m_wlSurface = m_surface->wlSurface();
  m_surface->setInputRegion({InputRect::fromLayout(m_card.rect())});
  m_surface->requestRedraw();
  if (keyboardPlan.relaxed.has_value()) {
    const std::uint64_t gen = m_destroyGeneration;
    m_keyboardRelaxTimer.start(kKeyboardRelaxDelay, [this, gen, relaxed = *keyboardPlan.relaxed] {
      if (m_destroyGeneration != gen || !isAttachedOpen() || m_layerSurface == nullptr || m_closing) {
        return;
      }
      applyKeyboardRelaxation(relaxed);
    });
  }
  kLog.debug("panel manager: opened \"{}\"", panelId);
  if (m_panelOpenedCallback) {
    m_panelOpenedCallback();
  }
}

void PanelManager::measureOutput() {
  const auto& output = *m_platform->findOutputByWl(m_output);
  m_placementRequest.outputWidth = output.effectiveLogicalWidth();
  m_placementRequest.outputHeight = output.effectiveLogicalHeight();
  m_placementRequest.frame =
      pollen::desktop::config::resolveScreenFrameThickness(m_config->config().shell.screenFrame, output);
}

void PanelManager::setRevealEdge(const panel_placement::Placement& placement) {
  m_reveal.setEdge(
      placement.attached() ? std::optional(attached_panel::revealDirection(placement.edge)) : std::nullopt
  );
}

LayerSurface* PanelManager::hostSurface() const {
  return m_hostBarName.empty() ? nullptr : m_panelHostProvider(m_output, m_hostBarName);
}

void PanelManager::activateClickShield() {
  if (m_activePanel == nullptr || m_platform == nullptr) {
    return;
  }
  std::vector<wl_output*> outputs;
  outputs.reserve(m_platform->outputs().size());
  for (const auto& wlOutput : m_platform->outputs()) {
    if (wlOutput.output != nullptr) {
      outputs.push_back(wlOutput.output);
    }
  }
  m_clickShield.activate(outputs, m_clickShieldExcludeRectsProvider);
  m_platform->wayland().setPopupGrabHost(this);
  m_clickShield.setPopupActive(m_attachedPopupCount > 0 || !m_grabbingPopups.empty());
}

// Let a portal window receive input without tearing down the panel or its view.
void PanelManager::setExternalDialogActive(bool active) {
  if (m_externalDialogActive == active || !m_layerSurface || !m_sceneRoot || m_closing) {
    return;
  }
  m_externalDialogActive = active;
  m_sceneRoot->setOpacity(active ? 0.0F : 1.0F);
  if (active) {
    updateBackdrop();
    m_keyboardRelaxTimer.stop();
    m_clickShield.deactivate();
    applyKeyboardRelaxation(LayerShellKeyboard::None);
    m_surface->setInputRegion({});
    m_layerSurface->clearMaterial();
  } else {
    restorePanelInput();
  }
  m_surface->requestRedraw();
}

void PanelManager::restorePanelInput() {
  const auto plan = panel_policy::keyboardPlan(m_activePanel->keyboardMode(), m_reveal.attached());
  m_keyboardRelaxTimer.stop();
  applyKeyboardRelaxation(plan.relaxed.value_or(plan.initial));
  if (m_panelOutputInputRect) {
    activateClickShield();
  }
  m_card.resize(m_card.rect().width, m_card.rect().height);
}

void PanelManager::applyKeyboardRelaxation(LayerShellKeyboard mode) {
  if (m_layerSurface != nullptr) {
    m_layerSurface->setKeyboardInteractivity(mode);
  }
}

void PanelManager::deactivateOutsideClickHandlers() {
  m_clickShield.deactivate();
  if (m_platform != nullptr && m_platform->wayland().popupGrabHost() == this) {
    m_platform->wayland().setPopupGrabHost(nullptr);
  }
  m_grabbingPopups.clear();
}

void PanelManager::closePanel(bool animateClose) {
  if (!isOpen() || m_inTransition || m_closing) {
    return;
  }

  kLog.debug("panel manager: closing \"{}\"", m_activePanelId);

  // Drop the outside-click handlers as soon as close starts.
  // During the close animation we want clicks on apps to behave normally.
  deactivateOutsideClickHandlers();

  m_closing = true;
  if (animateClose
      && !m_attachedOpenAnimationPending
      && MotionService::instance().enabled()
      && m_sceneRoot != nullptr
      && m_activePanel != nullptr
      && m_activePanel->wantsCloseAnimation()) {
    ++m_destroyGeneration;
    m_inputDispatcher.stashTabFocus();
    m_inputDispatcher.setSceneRoot(nullptr);
    animateReveal();
    m_surface->requestRedraw();
  } else {
    destroyPanel();
  }
}

void PanelManager::closePanelForCapture(std::function<void()> afterClose) {
  if (m_afterCaptureClose) {
    return;
  }
  if (!isOpen() || m_surface == nullptr || m_wlSurface == nullptr || m_inTransition) {
    closePanel(/*animateClose=*/false);
    DeferredCall::callLater(std::move(afterClose));
    return;
  }

  m_afterCaptureClose = std::move(afterClose);
  m_closing = true;
  m_attachedOpenAnimationPending = false;
  const std::uint64_t generation = ++m_destroyGeneration;
  deactivateOutsideClickHandlers();
  m_inputDispatcher.setSceneRoot(nullptr);
  TooltipManager::instance().forceDestroy();
  if (m_activePopup != nullptr) {
    m_activePopup->close();
    m_activePopup = nullptr;
  }
  m_animations.cancelAll();
  m_keyboardRelaxTimer.stop();
  m_surface->setPrepareFrameCallback({});
  m_surface->setFrameTickCallback({});
  m_surface->setUpdateCallback({});
  m_surface->setSceneRoot(nullptr);
  m_paletteConn = {};
  m_layerSurface->clearMaterial();
  m_backdrop.apply(m_output, 0.0F);
  m_surface->setOpaque(false);
  m_surface->setInputRegion({});
  m_surface->discardPendingFrameCallback();

  const bool waiting = m_captureClear.start(m_wlSurface, [this, generation] {
    if (m_destroyGeneration == generation && m_closing) {
      destroyPanel();
    }
  });
  if (!waiting) {
    kLog.warn("could not wait for the panel's clear frame; closing before capture");
    destroyPanel();
    return;
  }

  // The caller defers this handoff out of input dispatch. Submit the clear buffer
  // now so no intervening state-only commit can claim its frame callback.
  m_surface->renderNow();
}

void PanelManager::destroyPanel() {
  wl_output* const attachedOutput = m_output;
  const std::string attachedBarName = m_hostBarName;
  m_captureClear.cancel();
  // Defensive: closePanel deactivates first, but destroyPanel can also be
  // reached directly when openPanel preempts an open panel.
  deactivateOutsideClickHandlers();
  m_animations.cancelAll();
  m_externalDialogActive = false;
  m_closing = false;
  m_pointerInside = false;
  m_attachedPopupCount = 0;
  m_inputDispatcher.setSceneRoot(nullptr);
  // Hover leave only fades tooltips asynchronously. Destroy them (and any
  // open context menu) before the layer surface: xdg_popup must die first.
  TooltipManager::instance().restoreBarTooltipsForPanel(m_activePanelId);
  TooltipManager::instance().forceDestroy();
  if (m_activePopup != nullptr) {
    m_activePopup->close();
    m_activePopup = nullptr;
  }
  if (m_activePanel != nullptr) {
    m_activePanel->onClose();
  }
  m_paletteConn = {};
  m_backdrop.apply(m_output, 0.0F);
  m_selectPopup.reset();
  m_sceneRoot.reset();
  resetPanelState();
  if (m_platform != nullptr) {
    m_platform->stopKeyRepeat();
  }
  if (!attachedBarName.empty()) {
    m_attachedPanelStateCallback(attachedOutput, attachedBarName, false);
  }
  if (m_panelClosedCallback) {
    m_panelClosedCallback();
  }
  if (m_afterCaptureClose) {
    m_afterCaptureClose();
    m_afterCaptureClose = {};
  }
}

void PanelManager::resetPanelState() {
  m_surface.reset();
  m_layerSurface = nullptr;
  m_output = nullptr;
  m_wlSurface = nullptr;
  m_panelLayer = LayerShellLayer::Top;
  m_activePanel = nullptr;
  m_activePanelId.clear();
  m_pendingOpenContext.clear();
  m_panelOutputInputRect.reset();
  m_detachedBackgroundOpacity = 1.0F;
  m_keyboardRelaxTimer.stop();
  m_sourceBarName.clear();
  m_hostBarName.clear();
  m_placementRequest = {};
  m_card.reset();
  m_reveal.reset();
  m_attachedOpenAnimationPending = false;
}

void PanelManager::togglePanel(const std::string& panelId, PanelOpenRequest request) {
  if (m_persistentHost.hasPanel(panelId)) {
    if (m_persistentHost.isOpen(panelId)) {
      m_persistentHost.close(panelId);
      return;
    }
    openPanel(panelId, request);
    return;
  }
  if (isOpen() && !m_closing && m_activePanelId == panelId) {
    if (request.context.empty() || m_activePanel->isContextActive(request.context)) {
      closePanel();
      return;
    }
    if (!request.hasAnchorPosition || !panel_policy::opensNearClick(m_config->config(), panelId, *m_activePanel)) {
      m_activePanel->onOpen(request.context);
      refresh();
      return;
    }
  }
  openPanel(panelId, request);
}

void PanelManager::showPanel(const std::string& panelId, PanelOpenRequest request) {
  if (m_persistentHost.hasPanel(panelId)) {
    if (!m_persistentHost.isOpen(panelId)) {
      openPanel(panelId, request);
    }
    return;
  }
  if (isOpen() && !m_closing && m_activePanelId == panelId) {
    if (!request.context.empty() && !m_activePanel->isContextActive(request.context)) {
      m_activePanel->onOpen(request.context);
    }
    refresh();
    return;
  }
  openPanel(panelId, request);
}

bool PanelManager::onPointerEvent(const PointerEvent& event) {
  const bool ignorePointer = (m_activePanel != nullptr && m_activePanel->ignorePointerEvent());

  // A context menu may belong to a persistent plugin panel, for which the
  // ordinary single-panel host is closed. Route the grabbing popup first.
  if (m_activePopup != nullptr) {
    const bool onPopup = (event.surface != nullptr && event.surface == m_activePopup->wlSurface());
    if (ignorePointer && onPopup) {
      return true;
    }
    if (m_activePopup->onPointerEvent(event)) {
      return true;
    }
    if (event.type == PointerEvent::Type::Button && event.pressed) {
      m_activePopup->close();
      return true;
    }
  }

  // Persistent panels own separate surfaces; the host claims only its own.
  if (m_persistentHost.onPointerEvent(event)) {
    return true;
  }
  if (!isOpen() || m_inTransition) {
    return false;
  }

  if (m_selectPopup != nullptr && m_selectPopup->isSelectDropdownOpen()) {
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
    if (event.surface == m_wlSurface) {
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
    if (event.surface == m_wlSurface) {
      m_pointerInside = true;
      if (!ignorePointer) {
        m_inputDispatcher.pointerEnter(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
      }
    }
    break;
  }
  case PointerEvent::Type::Leave: {
    if (event.surface == m_wlSurface) {
      m_pointerInside = false;
      if (!ignorePointer) {
        m_inputDispatcher.pointerLeave();
      }
    }
    break;
  }
  case PointerEvent::Type::Motion: {
    if (!m_pointerInside || ignorePointer) {
      return false;
    }
    m_inputDispatcher.pointerMotion(static_cast<float>(event.sx), static_cast<float>(event.sy), 0);
    break;
  }
  case PointerEvent::Type::Button: {
    if (!ignorePointer
        && !m_closing
        && !m_externalDialogActive
        && m_activePanel->handleGlobalButton(event.button, event.pressed)) {
      return true;
    }
    if (!m_pointerInside) {
      if (event.pressed) {
        closePanel();
      }
      return false;
    }
    if (ignorePointer) {
      return true;
    }
    if (event.pressed
        && event.surface == m_wlSurface
        && m_inputDispatcher.hoveredArea() == nullptr
        && m_activePanel->dismissTransientUi()) {
      refresh();
      return true;
    }
    m_inputDispatcher.pointerButton(
        static_cast<float>(event.sx), static_cast<float>(event.sy), event.button, event.pressed, event.serial,
        event.time, event.touch
    );
    break;
  }
  case PointerEvent::Type::Axis: {
    if (!m_pointerInside || ignorePointer) {
      return false;
    }
    m_inputDispatcher.pointerAxis(
        static_cast<float>(event.sx), static_cast<float>(event.sy), event.axis, event.axisSource, event.axisValue,
        event.axisDiscrete, event.axisValue120, event.axisLines
    );
    break;
  }
  }

  requestDirtyFrame(m_activePanel != nullptr && m_activePanel->deferPointerRelayout());

  return m_pointerInside;
}

bool PanelManager::isOpen() const noexcept { return m_surface != nullptr && m_activePanel != nullptr; }

bool PanelManager::isOpenPanel(std::string_view panelId) const noexcept {
  if (m_persistentHost.hasPanel(panelId)) {
    return m_persistentHost.isOpen(panelId);
  }
  return isOpen() && m_activePanelId == panelId;
}

bool PanelManager::isPanelTransitionActive() const noexcept {
  if (!isOpen() && !m_closing) {
    return false;
  }
  if (m_closing || m_attachedOpenAnimationPending) {
    return true;
  }
  return m_reveal.progress() < 0.999F;
}

bool PanelManager::isAttachedOpen() const noexcept { return isOpen() && m_reveal.attached(); }

wl_output* PanelManager::attachedPanelOutput() const noexcept { return m_output; }

std::string_view PanelManager::attachedSourceBarName() const noexcept { return m_sourceBarName; }

std::string_view PanelManager::hostBarName() const noexcept { return m_hostBarName; }

const std::string& PanelManager::activePanelId() const noexcept { return m_activePanelId; }

bool PanelManager::isActivePanelContext(std::string_view context) const noexcept {
  if (!isOpen() || m_activePanel == nullptr) {
    return false;
  }
  return m_activePanel->isContextActive(context);
}

void PanelManager::refresh() {
  m_persistentHost.refresh();
  if (!isOpen() || m_renderContext == nullptr || m_activePanel == nullptr || m_surface == nullptr) {
    return;
  }
  if (m_activePanel->deferExternalRefresh()) {
    return;
  }

  m_surface->requestUpdate();
}

void PanelManager::refreshPanel(std::string_view panelId) {
  if (m_persistentHost.hasPanel(panelId)) {
    m_persistentHost.refreshPanel(panelId);
    return;
  }
  if (isOpenPanel(panelId)) {
    refresh();
  }
}

void PanelManager::closePanelById(std::string_view panelId) {
  if (m_persistentHost.hasPanel(panelId)) {
    m_persistentHost.close(std::string(panelId));
    return;
  }
  if (isOpenPanel(panelId)) {
    closePanel();
  }
}

void PanelManager::requestAnimationFrameForPanel(std::string_view panelId) {
  if (m_persistentHost.hasPanel(panelId)) {
    m_persistentHost.requestAnimationFrame(panelId);
    return;
  }
  if (isOpenPanel(panelId)) {
    requestRedraw();
  }
}

void PanelManager::onIconThemeChanged() {
  m_persistentHost.onIconThemeChanged();
  if (!isOpen() || m_activePanel == nullptr || m_surface == nullptr) {
    return;
  }

  m_activePanel->onIconThemeChanged();
  m_surface->requestUpdate();
}

void PanelManager::focusArea(InputArea* area) {
  if (!isOpen() || m_sceneRoot == nullptr) {
    return;
  }
  m_inputDispatcher.setFocus(area);
}

void PanelManager::requestUpdateOnly() {
  if (!isOpen() || m_surface == nullptr) {
    return;
  }
  m_surface->requestUpdateOnly();
}

void PanelManager::requestLayout() {
  if (!isOpen() || m_surface == nullptr) {
    return;
  }
  m_surface->requestLayout();
}

void PanelManager::requestRedraw() {
  if (!isOpen() || m_surface == nullptr) {
    return;
  }
  m_surface->requestRedraw();
}

void PanelManager::requestFrameTick() {
  if (!isOpen() || m_surface == nullptr) {
    return;
  }
  m_surface->requestFrameTick();
}

void PanelManager::close() { closePanel(); }

void PanelManager::setActivePopup(ContextMenuPopup* popup) {
  if (m_selectPopup != nullptr && m_selectPopup->isSelectDropdownOpen()) {
    m_selectPopup->closeSelectDropdown();
  }
  if (m_activePopup != nullptr && m_activePopup != popup) {
    m_activePopup->close();
  }
  m_activePopup = popup;
}

void PanelManager::clearActivePopup() { m_activePopup = nullptr; }

void PanelManager::registerPopupSurface(wl_surface* surface) {
  if (surface == nullptr) {
    return;
  }
  m_grabbingPopups.insert(surface);
  m_clickShield.setPopupActive(true);
}

void PanelManager::unregisterPopupSurface(wl_surface* surface) {
  if (surface == nullptr) {
    return;
  }
  m_grabbingPopups.erase(surface);
  m_clickShield.setPopupActive(m_attachedPopupCount > 0 || !m_grabbingPopups.empty());
}

void PanelManager::beginAttachedPopup(wl_surface* surface) {
  if (surface == nullptr || surface != m_wlSurface) {
    return;
  }
  ++m_attachedPopupCount;
  m_clickShield.setPopupActive(true);
}

void PanelManager::endAttachedPopup(wl_surface* surface) {
  if (surface == nullptr || surface != m_wlSurface) {
    return;
  }
  if (m_attachedPopupCount > 0) {
    --m_attachedPopupCount;
  }
  if (m_attachedPopupCount > 0) {
    return;
  }
  m_clickShield.setPopupActive(!m_grabbingPopups.empty());
  m_pointerInside =
      m_platform != nullptr && m_platform->hasPointerPosition() && m_platform->lastPointerSurface() == m_wlSurface;
  const bool ignorePointer = (m_activePanel != nullptr && m_activePanel->ignorePointerEvent());
  if (m_pointerInside) {
    if (!ignorePointer) {
      m_inputDispatcher.pointerEnter(
          static_cast<float>(m_platform->lastPointerX()), static_cast<float>(m_platform->lastPointerY()),
          m_platform->lastInputSerial()
      );
    }
  } else {
    if (!ignorePointer) {
      m_inputDispatcher.pointerLeave();
    }
  }
  requestRedraw();
}

std::optional<LayerPopupParentContext> PanelManager::popupParentContextForSurface(wl_surface* surface) const noexcept {
  if (surface == nullptr || surface != m_wlSurface) {
    return std::nullopt;
  }
  return fallbackPopupParentContext();
}

std::optional<LayerPopupParentContext> PanelManager::fallbackPopupParentContext() const noexcept {
  if (!isOpen() || m_surface == nullptr || m_wlSurface == nullptr || m_layerSurface == nullptr) {
    return std::nullopt;
  }

  const std::uint32_t width = m_surface->width();
  const std::uint32_t height = m_surface->height();
  zwlr_layer_surface_v1* layerSurface = m_layerSurface->layerSurface();
  if (layerSurface == nullptr || width == 0 || height == 0) {
    return std::nullopt;
  }
  return LayerPopupParentContext{
      .surface = m_wlSurface,
      .attach = LayerShell::popupAttach(layerSurface),
      .output = m_output,
      .width = width,
      .height = height,
  };
}

std::optional<LayerPopupParentContext>
PanelManager::popupParentContextForPanel(std::string_view panelId) const noexcept {
  if (m_persistentHost.hasPanel(panelId)) {
    return m_persistentHost.popupParentContext(panelId);
  }
  if (panelId != m_activePanelId) {
    return std::nullopt;
  }
  return fallbackPopupParentContext();
}

void PanelManager::onKeyboardFocusLost(wl_surface* surface) {
  m_persistentHost.onKeyboardFocusLost(surface);
  if (surface == nullptr || !isOpen() || m_activePanel == nullptr) {
    return;
  }
  const bool onSelectPopup =
      m_selectPopup != nullptr && m_selectPopup->isSelectDropdownOpen() && surface == m_selectPopup->wlSurface();
  if (surface == m_wlSurface || onSelectPopup) {
    m_activePanel->onKeyboardFocusLost();
  }
}

bool PanelManager::onKeyboardEvent(const KeyboardEvent& event) {
  if (m_persistentHost.onKeyboardEvent(event)) {
    return true;
  }
  if (!isOpen() || m_closing) {
    return false;
  }

  // Gate on compositor focus: route keys only when the surface owning this panel
  // input is the one the compositor reports as keyboard-focused.
  if (m_platform != nullptr) {
    wl_surface* const kbSurface = m_platform->lastKeyboardSurface();
    const bool onPanel = (m_wlSurface != nullptr && kbSurface == m_wlSurface);
    const bool onSelectPopup =
        (m_selectPopup != nullptr && m_selectPopup->isSelectDropdownOpen() && kbSurface == m_selectPopup->wlSurface());
    if (!onPanel && !onSelectPopup) {
      return false;
    }
  }

  if (m_selectPopup != nullptr && m_selectPopup->isSelectDropdownOpen()) {
    m_selectPopup->onKeyboardEvent(event);
    return true;
  }

  if (event.pressed && KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
    if (m_activePanel != nullptr
        && m_activePanel->handleGlobalKey(event.sym, event.modifiers, event.pressed, event.preedit, event.repeat)) {
      requestDirtyFrame();
      return true;
    }
    if (m_activePanel != nullptr && m_activePanel->dismissTransientUi()) {
      requestDirtyFrame();
      return true;
    }
    closePanel();
    return true;
  }

  // A focused text input owns plain printable keys; the panel's global key
  // handler must not claim them (Space is a Validate chord but must type a space).
  const InputArea* const focusedArea = m_inputDispatcher.focusedArea();
  const bool textInputFocused = focusedArea != nullptr && focusedArea->textInputClient() != nullptr;
  const bool reserveForTextInput =
      event.pressed && textInputFocused && isPlainPrintableKey(event.utf32, event.modifiers, event.preedit);

  if (!reserveForTextInput
      && m_activePanel != nullptr
      && m_activePanel->handleGlobalKey(event.sym, event.modifiers, event.pressed, event.preedit, event.repeat)) {
    requestDirtyFrame();
    return true;
  }

  m_inputDispatcher.keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
  requestDirtyFrame();
  return true;
}

// Pointer and key handling often only affects visual state: relayout only when the scene asks for it.
void PanelManager::requestDirtyFrame(bool deferLayout) {
  if (m_surface == nullptr || m_sceneRoot == nullptr) {
    return;
  }
  if (m_sceneRoot->layoutDirty() && !deferLayout) {
    m_surface->requestLayout();
  } else if (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty()) {
    m_surface->requestRedraw();
  }
}

void PanelManager::animateReveal() {
  m_reveal.animate(
      m_animations, *m_sceneRoot, m_closing ? 0.0F : 1.0F, [this] { applyReveal(); },
      [this] {
        if (m_closing) {
          DeferredCall::callLater([this, gen = m_destroyGeneration] {
            if (m_closing && m_destroyGeneration == gen) {
              destroyPanel();
            }
          });
        }
      }
  );
}

void PanelManager::applyReveal() {
  if (!m_sceneRoot) {
    return;
  }
  updateBackdrop();
  // Bar recreation can replace the wl_surface without changing the output or bar name.
  const auto* host = hostSurface();
  m_reveal.apply({
      .root = *m_sceneRoot,
      .surface = *m_layerSurface,
      .panel = *m_activePanel,
      .config = *m_config,
      .card = m_card.rect(),
      .backgroundOpacity = m_detachedBackgroundOpacity,
      .settledHost = host && m_attachedPanelBarSettledCallback(m_output, m_hostBarName) ? host : nullptr,
      .joinsBar = !m_hostBarName.empty(),
      .hidden = m_externalDialogActive,
  });
}

void PanelManager::onCardMoved() {
  if (m_surface && !m_externalDialogActive) {
    m_surface->setInputRegion({InputRect::fromLayout(m_card.rect())});
  }
  if (m_panelOutputInputRect) {
    m_panelOutputInputRect = m_card.outputRect();
    if (m_output) {
      m_clickShield.setPanelInputRect(m_output, *m_panelOutputInputRect);
    }
  }
  applyReveal();
}

void PanelManager::startAttachedOpenAnimation() {
  if (!m_attachedOpenAnimationPending || !m_sceneRoot || m_closing) {
    return;
  }
  if (hostSurface() && !m_attachedPanelBarSettledCallback(m_output, m_hostBarName)) {
    return;
  }

  m_attachedOpenAnimationPending = false;
  animateReveal();
}

float PanelManager::activeDetachedBackgroundOpacity() const noexcept {
  if (m_activePanel != nullptr) {
    if (const auto overrideVal = m_activePanel->detachedBackgroundOpacityOverride(); overrideVal.has_value()) {
      return *overrideVal;
    }
  }
  return shell::panel_surface::backgroundOpacity(m_config);
}

void PanelManager::updateCardOpacity() {
  const float opacity =
      m_reveal.attached() ? m_config->config().shell.material.backgroundOpacity : m_detachedBackgroundOpacity;
  m_activePanel->setPanelCardOpacity(shell::panel_surface::cardOpacity(m_config, opacity));
}

void PanelManager::onConfigReloaded() {
  m_persistentHost.onConfigReloaded();
  if (!isOpen() || m_config == nullptr || m_activePanel == nullptr) {
    return;
  }
  if (m_hostBarName.empty() && m_layerSurface != nullptr) {
    const LayerShellLayer panelLayer = panel_policy::floatingLayer(m_config->config(), m_activePanelId, *m_activePanel);
    if (panelLayer != m_panelLayer) {
      m_layerSurface->setLayer(panelLayer);
      m_panelLayer = panelLayer;
    }
  }

  if (m_reveal.attached()) {
    const auto bars = m_barSlotsProvider(m_output);
    const auto host = std::ranges::find(bars, m_hostBarName, [](const auto& bar) { return bar.config->name; });
    if (host != bars.end()) {
      // The reload may have replaced the bar's surface.
      m_attachedPanelStateCallback(m_output, m_hostBarName, true);
      onAttachedBarLayerChanged(m_output, m_hostBarName, host->config->layer);
    }
    float cardWidth = m_card.rect().width;
    float cardHeight = m_card.rect().height;
    if (const auto* output = m_platform->findOutputByWl(m_output); output && output->hasUsableGeometry()) {
      measureOutput();
      const auto placement = panel_placement::resolve(m_placementRequest, bars);
      // Follow the original host only. A panel does not jump to another bar while it is open.
      if (placement.attached() && placement.hostBar == m_hostBarName) {
        m_card.setPlacement(placement);
        setRevealEdge(placement);
        const auto& rect = placement.rect;
        cardWidth = std::min(cardWidth, static_cast<float>(rect.width));
        cardHeight = std::min(cardHeight, static_cast<float>(rect.height));
        m_layerSurface->setAnchorAndSize(
            placement.anchor, static_cast<std::uint32_t>(rect.width), static_cast<std::uint32_t>(rect.height)
        );
        m_layerSurface->setMargins(
            placement.marginTop, placement.marginRight, placement.marginBottom, placement.marginLeft
        );
      }
    }
    m_card.resize(cardWidth, cardHeight);
  } else {
    m_detachedBackgroundOpacity = activeDetachedBackgroundOpacity();
    applyReveal();
  }
  updateCardOpacity();
  m_surface->requestUpdate();
  m_surface->requestRedraw();
}

void PanelManager::buildScene(std::uint32_t width, std::uint32_t height) {
  uiAssertNotRendering("PanelManager::buildScene");
  if (m_renderContext == nullptr || m_activePanel == nullptr) {
    return;
  }
  Renderer& renderer = m_surface->renderTarget().renderer();

  const auto w = static_cast<float>(width);
  const auto h = static_cast<float>(height);

  if (m_sceneRoot == nullptr) {
    m_sceneRoot = ui::node({});
    m_sceneRoot->setAnimationManager(&m_animations);
    if (m_layerSurface != nullptr && m_renderContext != nullptr) {
      m_selectPopup = std::make_unique<SelectDropdownPopup>(m_platform->wayland(), *m_renderContext);
      m_selectPopup->setParent(LayerShell::popupAttach(m_layerSurface->layerSurface()), m_wlSurface, m_output);
      m_sceneRoot->setPopupContext(m_selectPopup.get());
    }
    m_sceneRoot->setSize(w, h);

    Node& sceneParent = m_reveal.mount(*m_sceneRoot);
    if (!m_reveal.attached()) {
      m_detachedBackgroundOpacity = activeDetachedBackgroundOpacity();
    }

    if (m_activePanel->hasDecoration()) {
      m_paletteConn = paletteChanged().connect([this] { applyReveal(); });
    }

    // Create panel content inside a wrapper node for staggered fade-in
    auto contentWrapper = ui::node({});
    m_card.mount(*m_activePanel, *m_sceneRoot, *contentWrapper);
    m_activePanel->setAnimationManager(&m_animations);
    updateCardOpacity();
    m_activePanel->create();
    m_activePanel->onOpen(m_pendingOpenContext);
    m_pendingOpenContext.clear();
    if (m_activePanel->root() != nullptr) {
      contentWrapper->addChild(m_activePanel->releaseRoot());
    }
    sceneParent.addChild(std::move(contentWrapper));

    m_inputDispatcher.setSceneRoot(m_sceneRoot.get());
    m_inputDispatcher.setTextInputContext(m_wlSurface, m_platform->wayland().textInputService());
    m_inputDispatcher.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
      m_platform->setCursorShape(serial, shape);
    });
    m_inputDispatcher.setHoverChangeCallback([this](InputArea* /*old*/, InputArea* next) {
      if (m_layerSurface != nullptr) {
        TooltipManager::instance().onHoverChange(next, m_layerSurface->layerSurface(), m_output);
      }
    });
    m_inputDispatcher.setFocusChangeCallback([this](InputArea* /*old*/, InputArea* next) {
      if (m_activePanel != nullptr && next != nullptr) {
        m_activePanel->scrollFocusedInputIntoView(next);
      }
    });

    if (m_reveal.attached()) {
      m_attachedOpenAnimationPending = true;
    } else {
      animateReveal();
    }

    m_surface->setSceneRoot(m_sceneRoot.get());

    // Set initial keyboard focus if the panel requests it
    if (m_activePanel != nullptr) {
      if (auto* focusArea = m_activePanel->initialFocusArea(); focusArea != nullptr) {
        m_inputDispatcher.setFocus(focusArea);
      }
    }
  }

  m_sceneRoot->setSize(w, h);

  if (!m_reveal.attached()) {
    m_card.fitSurface(static_cast<int>(width), static_cast<int>(height));
    m_surface->setInputRegion({InputRect::fromLayout(m_card.rect())});
  }

  applyReveal();

  m_card.placeContent();
  {
    UiPhaseScope updatePhase(UiPhase::Update);
    m_activePanel->update(renderer);
  }
  {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    m_card.layout(renderer, true, nullptr);
  }
  applyPendingPanelFocus();
  if (m_pointerInside && (m_activePanel == nullptr || !m_activePanel->ignorePointerEvent())) {
    m_inputDispatcher.syncPointerHover();
  }
}

void PanelManager::applyPendingPanelFocus() {
  if (m_activePanel == nullptr) {
    return;
  }
  if (auto* area = m_activePanel->takePendingFocusArea(); area != nullptr) {
    m_inputDispatcher.setFocus(area);
  }
}

void PanelManager::prepareFrame(bool needsUpdate, bool needsLayout) {
  if (!m_renderContext || !m_surface || !m_activePanel || !m_renderContext->makeCurrent(m_surface->renderTarget())) {
    return;
  }
  Renderer& renderer = m_surface->renderTarget().renderer();

  const auto width = m_surface->width();
  const auto height = m_surface->height();

  const bool needsSceneBuild = m_sceneRoot == nullptr
      || static_cast<std::uint32_t>(std::round(m_sceneRoot->width())) != width
      || static_cast<std::uint32_t>(std::round(m_sceneRoot->height())) != height;
  if (needsSceneBuild) {
    buildScene(width, height);
    return;
  }

  std::unique_ptr<Node> previous;
  if (needsUpdate) {
    if (needsLayout && m_card.fitsContent()) {
      previous =
          panel_resize::beforeUpdate(*m_renderContext, m_surface->renderTarget(), *m_activePanel, m_card.content());
    }
    UiPhaseScope updatePhase(UiPhase::Update);
    m_activePanel->update(renderer);
  }
  if (needsLayout) {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    if (m_activePanel != nullptr) {
      m_card.layout(renderer, needsUpdate, std::move(previous));
    }
    if (m_pointerInside && (m_activePanel == nullptr || !m_activePanel->ignorePointerEvent())) {
      m_inputDispatcher.syncPointerHover();
    }
  }
  if (needsUpdate || needsLayout) {
    applyPendingPanelFocus();
  }
}

std::vector<std::string> PanelManager::availablePanelIds() const {
  std::vector<std::string> ids;
  ids.reserve(m_panels.size());
  for (const auto& entry : m_panels) {
    ids.push_back(entry.first);
  }
  m_persistentHost.appendPanelIds(ids);
  return ids;
}

void PanelManager::registerIpc(IpcService& ipc) {
  auto unknownPanelError = [this](const std::string& panelId) {
    std::vector<std::string> ids = availablePanelIds();
    std::ranges::sort(ids);

    std::string error = "unknown panel \"" + panelId + "\"";
    if (!ids.empty()) {
      error += " (available: " + StringUtils::join(ids, ", ") + ")";
    }
    return std::unexpected(std::move(error));
  };

  ipc.bind(
      pollen::desktop::cli::msg::panelToggle,
      [this, unknownPanelError](const IpcService::Args& args) -> IpcService::Result {
        const std::string panelId(args.positionals.front());
        if (!m_panels.contains(panelId) && !m_persistentHost.hasPanel(panelId)) {
          return unknownPanelError(panelId);
        }
        togglePanel(panelId, PanelOpenRequest{.context = args.joinedRemaining});
        return {};
      }
  );

  ipc.bind(
      pollen::desktop::cli::msg::panelOpen,
      [this, unknownPanelError](const IpcService::Args& args) -> IpcService::Result {
        const std::string panelId(args.positionals.front());
        if (!m_panels.contains(panelId) && !m_persistentHost.hasPanel(panelId)) {
          return unknownPanelError(panelId);
        }
        if (isOpen() && !m_closing && m_activePanelId == panelId) {
          if (!args.joinedRemaining.empty() && m_activePanel != nullptr) {
            m_activePanel->onOpen(args.joinedRemaining);
            refresh();
          }
          return {};
        }
        openPanel(panelId, PanelOpenRequest{.context = args.joinedRemaining});
        return {};
      }
  );

  ipc.bind(
      pollen::desktop::cli::msg::panelClose,
      [this, unknownPanelError](const IpcService::Args& args) -> IpcService::Result {
        if (args.positionals.empty()) {
          closePanel();
          return {};
        }
        const std::string panelId(args.positionals.front());
        if (m_persistentHost.hasPanel(panelId)) {
          m_persistentHost.close(panelId);
        } else if (!m_panels.contains(panelId)) {
          return unknownPanelError(panelId);
        } else if (isOpenPanel(panelId)) {
          closePanel();
        }
        return {};
      }
  );
}
