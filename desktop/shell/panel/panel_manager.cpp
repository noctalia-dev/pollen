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
#include "render/core/render_math.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "scripting/plugin_id.h"
#include "scripting/plugin_panel_shell.h"
#include "shell/panel/panel.h"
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
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <wayland-client-protocol.h>

PanelManager* PanelManager::s_instance = nullptr;

namespace {

  constexpr Logger kLog("panel");
  constexpr auto kKeyboardRelaxDelay = std::chrono::milliseconds(100);
  constexpr auto kCaptureCloseTimeout = std::chrono::milliseconds(250);

  // Layer-shell keyboard interactivity for a panel surface: `initial` is applied at
  // map time, `relaxed` (when set) shortly after by m_keyboardRelaxTimer.
  struct PanelKeyboardPlan {
    LayerShellKeyboard initial = LayerShellKeyboard::None;
    std::optional<LayerShellKeyboard> relaxed;
  };

  // Delay exclusive focus until the attached panel has mapped above the bar.
  PanelKeyboardPlan resolvePanelKeyboardPlan(LayerShellKeyboard mode, bool attached) {
    if (attached && mode != LayerShellKeyboard::None) {
      return {.initial = LayerShellKeyboard::None, .relaxed = LayerShellKeyboard::Exclusive};
    }
    return {.initial = mode};
  }

  // `shell.panel_anchor_bar` wins, then the bar that opened the panel, then the first one on screen.
  std::string resolveSourceBar(
      std::span<const panel_placement::BarSlot> bars, std::string_view anchorBar, std::string_view openingBar
  ) {
    const std::string_view wanted = !anchorBar.empty() ? anchorBar : openingBar;
    const panel_placement::BarSlot* first = nullptr;
    for (const auto& bar : bars) {
      if (!bar.joinable) {
        continue;
      }
      if (bar.config->name == wanted) {
        return bar.config->name;
      }
      first = first ? first : &bar;
    }
    return first ? first->config->name : std::string();
  }

  // Screen position of a built-in panel (one of kPanelPositions).
  // "auto" follows the bar, and is the default for any non-built-in panel.
  std::string resolvePanelPosition(const ConfigService* configService, std::string_view panelId) {
    if (configService == nullptr) {
      return "auto";
    }
    const auto& pc = configService->config().shell.panel;
    if (panelId == "control-center") {
      return pc.controlCenterPosition;
    }
    if (panelId == "launcher") {
      return pc.launcherPosition;
    }
    if (panelId == "clipboard") {
      return pc.clipboardPosition;
    }
    if (panelId == "wallpaper") {
      return pc.wallpaperPosition;
    }
    if (panelId == "session") {
      return pc.sessionPosition;
    }
    return "auto";
  }

  bool isBuiltinPanel(std::string_view panelId) {
    return panelId == "clipboard"
        || panelId == "control-center"
        || panelId == "launcher"
        || panelId == "session"
        || panelId == "wallpaper";
  }

  LayerShellLayer resolveFloatingPanelLayer(std::string_view panelId, const Panel& panel) {
    return isBuiltinPanel(panelId) || scripting::panelLayerFollowsFloating(panel.panelLayerToken())
        ? LayerShellLayer::Overlay
        : panel.layer();
  }

  LayerShellLayer attachedPanelLayerFromBarPolicy(std::string_view layer) {
    return layer == "auto" ? LayerShellLayer::Overlay : layerShellLayerFromConfig(layer);
  }

  bool openNearClickEnabledForPanel(const ConfigService* configService, std::string_view panelId) {
    if (panelId == "tray-drawer") {
      return true;
    }
    if (configService == nullptr) {
      return false;
    }
    const auto& pc = configService->config().shell.panel;
    // A floating panel pinned to a fixed screen position ignores open-near-click.
    const auto pinned = [](PanelPlacement placement, const std::string& position) {
      return placement == PanelPlacement::Floating && position != "auto";
    };
    if (panelId == "control-center") {
      return !pinned(pc.controlCenterPlacement, pc.controlCenterPosition) && pc.openNearClickControlCenter;
    }
    if (panelId == "launcher") {
      return !pinned(pc.launcherPlacement, pc.launcherPosition) && pc.openNearClickLauncher;
    }
    if (panelId == "clipboard") {
      return !pinned(pc.clipboardPlacement, pc.clipboardPosition) && pc.openNearClickClipboard;
    }
    if (panelId == "wallpaper") {
      return !pinned(pc.wallpaperPlacement, pc.wallpaperPosition) && pc.openNearClickWallpaper;
    }
    if (panelId == "session") {
      return !pinned(pc.sessionPlacement, pc.sessionPosition) && pc.openNearClickSession;
    }
    return false;
  }

  bool openNearClickEnabled(const Panel* panel, std::string_view panelId, const ConfigService* configService) {
    if (panelId.contains(':')) {
      if (panel == nullptr) {
        return false;
      }
      const bool pinned = panel->panelPlacement() == PanelPlacement::Floating
          && panel->panelScreenPosition() != "auto"
          && panel->panelScreenPosition() != "center";
      return !pinned && panel->panelOpenNearClick();
    }
    return openNearClickEnabledForPanel(configService, panelId);
  }

} // namespace

PanelManager::PanelManager() { s_instance = this; }

PanelManager::~PanelManager() {
  deactivateOutsideClickHandlers();
  m_captureCloseTimer.stop();
  if (m_captureCloseFrame != nullptr) {
    wl_callback_destroy(m_captureCloseFrame);
  }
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
  m_persistentHost.initialize(platform, config, renderContext);
}

void PanelManager::onOutputChange() {
  std::erase_if(m_backdrops, [this](const auto& entry) {
    return !entry.second->isRunning() || !m_platform->findOutputByWl(entry.first);
  });
  // Establish stacking below bars before they map. Allocate a buffer only when shading is first used.
  for (const auto& output : m_platform->outputs()) {
    if (!output.done || !output.output || !output.hasUsableGeometry() || m_backdrops.contains(output.output)) {
      continue;
    }
    auto surface = std::make_unique<LayerSurface>(
        m_platform->wayland(),
        LayerSurfaceConfig{
            .nameSpace = "pollen-panel-backdrop",
            .anchor = LayerShellAnchor::Top | LayerShellAnchor::Left,
            .width = 1,
            .height = 1,
            .exclusiveZone = -1,
            .defaultWidth = 1,
            .defaultHeight = 1
        }
    );
    surface->setClickThrough(true);
    if (surface->initialize(output.output)) {
      m_backdrops.emplace(output.output, std::move(surface));
    }
  }
  if (isOpen()) {
    updateBackdrop(m_revealProgress);
  }
}

void PanelManager::updateBackdrop(float progress) {
  const auto it = m_backdrops.find(m_output);
  if (it == m_backdrops.end()) {
    return;
  }
  auto& surface = *it->second;
  const auto& config = m_config->config().backdrop;
  const auto* output = m_platform->findOutputByWl(m_output);
  // Mix the blurred desktop with the original first, then darken both by the same amount.
  const float tint = config.tintIntensity;
  const float opacity = tint + (1.0F - tint) * config.blurIntensity;
  if (!config.enabled
      || progress <= 0
      || opacity <= 0
      || m_externalDialogActive
      || m_afterCaptureClose
      || !output
      || !output->hasUsableGeometry()) {
    surface.clearMaterial();
    return;
  }
  surface.setRenderContext(m_renderContext);
  LayerMaterial material{};
  material.width = static_cast<float>(output->effectiveLogicalWidth());
  material.height = static_cast<float>(output->effectiveLogicalHeight());
  material.tint = shell::materialColor(rgba(0, 0, 0, tint / opacity));
  material.blur = config.blurIntensity > 0;
  material.detached = true;
  material.opacity = progress * opacity;
  surface.setMaterial(material);
}

void PanelManager::setOpenSettingsWindowCallback(std::function<void(std::string)> callback) {
  m_openSettingsWindow = std::move(callback);
}

void PanelManager::setOpenWidgetSettingsCallback(std::function<void(std::string, std::string)> callback) {
  m_openWidgetSettings = std::move(callback);
}

void PanelManager::setOpenPluginSettingsCallback(std::function<bool(std::string)> callback) {
  m_openPluginSettings = std::move(callback);
}

void PanelManager::setCloseSettingsWindowCallback(std::function<void()> callback) {
  m_closeSettingsWindow = std::move(callback);
}

void PanelManager::setToggleSettingsWindowCallback(std::function<void(std::string)> callback) {
  m_toggleSettingsWindow = std::move(callback);
}

void PanelManager::setCloseDesktopWidgetsEditorCallback(std::function<void()> callback) {
  m_closeDesktopWidgetsEditor = std::move(callback);
}

void PanelManager::openSettingsWindow(std::string context) {
  if (isOpen() && !m_closing) {
    closePanel();
  }
  if (m_openSettingsWindow) {
    m_openSettingsWindow(std::move(context));
  }
}

bool PanelManager::openPluginSettings(const std::string& pluginId) {
  if (!m_openPluginSettings) {
    return false;
  }
  if (isOpen() && !m_closing) {
    closePanel();
  }
  return m_openPluginSettings(pluginId);
}

void PanelManager::closeSettingsWindow() {
  if (m_closeSettingsWindow) {
    m_closeSettingsWindow();
  }
}

void PanelManager::toggleSettingsWindow(std::string context) {
  if (isOpen() && !m_closing) {
    closePanel();
  }
  if (m_toggleSettingsWindow) {
    m_toggleSettingsWindow(std::move(context));
    return;
  }
  if (m_openSettingsWindow) {
    m_openSettingsWindow(std::move(context));
  }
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
  const LayerShellLayer layer = attachedPanelLayerFromBarPolicy(layerPolicy);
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
    // Some compositors place an unpinned surface more accurately than tracked focus; go straight
    // to the probe below for them.
    if (!m_platform->prefersOutputProbe()) {
      request.output = m_platform->focusedInteractiveOutput(std::chrono::milliseconds(1200));
    }
    if (request.output == nullptr) {
      // No focus source resolved an output (e.g. a compositor with no focus
      // IPC/backend). Ask the compositor which output an unpinned surface lands
      // on (the focused one), then reopen with that concrete output so all the
      // normal placement (attached, bar-relative, per-output config) applies.
      // Falls back to the arbitrary first output if the probe times out.
      //
      // The open is deferred past this call, so the request's string_view fields
      // are copied into owned storage the continuation keeps alive.
      m_platform->probeFocusedOutput(
          [this, panelId, request, context = std::string(request.context),
           sourceBarName = std::string(request.sourceBarName)](wl_output* probed) mutable {
            request.output =
                probed != nullptr ? probed : m_platform->preferredInteractiveOutput(std::chrono::milliseconds(1200));
            if (request.output == nullptr) {
              return; // no usable output at all, so nothing to open on.
            }
            request.context = context;
            request.sourceBarName = sourceBarName;
            openPanel(panelId, request);
          },
          std::chrono::milliseconds(250)
      );
      return;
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
  std::string sourceBar = resolveSourceBar(bars, m_config->config().shell.panelAnchorBar, request.sourceBarName);
  const auto sameAnchor = [&] {
    if (!openNearClickEnabled(m_activePanel, panelId, m_config)) {
      return true;
    }
    if (!request.hasAnchorPosition) {
      return !m_contentFit.x.anchor && !m_contentFit.y.anchor;
    }
    return m_contentFit.x.anchor == request.anchorX || m_contentFit.y.anchor == request.anchorY;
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
  m_panelFillWidth = fillWidth;
  m_panelFillHeight = fillHeight;
  // A filled axis is sized by the compositor, so it cannot also follow the content.
  m_contentFit = {};
  m_contentFit.enabled =
      !fillHeight && (m_activePanel->fitsContentHeight() || m_activePanel->fittedCardSize().has_value());
  m_placementRequest = {
      .placement = activePlacement,
      .position = m_activePanelId.contains(':') ? m_activePanel->panelScreenPosition()
                                                : resolvePanelPosition(m_config, m_activePanelId),
      .sourceBar = m_sourceBarName,
      .width = static_cast<int>(m_activePanel->preferredWidth()),
      .height = static_cast<int>(m_activePanel->preferredHeight()),
      .fillWidth = fillWidth,
      .fillHeight = fillHeight,
      .gap = m_config->config().shell.panel.floatingOffset,
      .radius = Style::scaledRadiusXl(m_activePanel->contentScale()),
  };
  if (request.hasAnchorPosition && openNearClickEnabled(m_activePanel, m_activePanelId, m_config)) {
    m_placementRequest.anchor = {request.anchorX, request.anchorY};
  }
  measureOutput();
  const auto placement = panel_placement::resolve(m_placementRequest, bars);
  adoptPlacement(placement);
  m_hostBarName = placement.hostBar;
  const auto& rect = placement.rect;
  m_panelVisual = m_contentFit.bounds(static_cast<float>(rect.width), static_cast<float>(rect.height));

  m_panelLayer = resolveFloatingPanelLayer(m_activePanelId, *m_activePanel);
  if (!m_hostBarName.empty()) {
    const auto host = std::ranges::find(bars, m_hostBarName, [](const auto& bar) { return bar.config->name; });
    m_panelLayer = attachedPanelLayerFromBarPolicy(host->config->layer);
    // Promote an Auto host bar before either surface commits, so the bar and its
    // attached panel enter the Overlay layer together.
    m_attachedPanelStateCallback(m_output, m_hostBarName, true);
  }

  const auto keyboard = m_activePanel->keyboardMode();
  const bool wantsOutsideDismiss = m_activePanel->dismissOnOutsideClick() && keyboard != LayerShellKeyboard::None;
  const auto keyboardPlan = resolvePanelKeyboardPlan(keyboard, m_attached);
  // Keep the input-only shield out of the material group's stacking interval.
  if (wantsOutsideDismiss && !m_attached) {
    activateClickShield();
  }

  auto surfaceConfig = LayerSurfaceConfig{
      .nameSpace = m_attached ? "pollen-attached-panel" : "pollen-panel",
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
    if (m_attached) {
      activateClickShield();
    }
    m_panelOutputInputRect = rect;
    m_clickShield.setPanelInputRect(m_output, rect);
  }
  m_wlSurface = m_surface->wlSurface();
  m_surface->setInputRegion({InputRect::fromLayout(m_panelVisual)});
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

// Take over everything but the size of the visible card, which follows the content.
void PanelManager::adoptPlacement(const panel_placement::Placement& placement) {
  const auto adopt = [](CardAxis& axis, int origin, int extent, CardAxis::Align align, std::optional<float> anchor) {
    axis.origin = origin;
    axis.extent = extent;
    axis.align = align;
    axis.anchor = anchor;
  };
  adopt(m_contentFit.x, placement.rect.x, placement.rect.width, placement.alignX, placement.clickX);
  adopt(m_contentFit.y, placement.rect.y, placement.rect.height, placement.alignY, placement.clickY);
  m_attached = placement.attached();
  m_attachedRevealDirection = attached_panel::revealDirection(placement.edge);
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
    updateBackdrop(0);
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
  const auto plan = resolvePanelKeyboardPlan(m_activePanel->keyboardMode(), m_attached);
  m_keyboardRelaxTimer.stop();
  applyKeyboardRelaxation(plan.relaxed.value_or(plan.initial));
  if (m_panelOutputInputRect) {
    activateClickShield();
  }
  setCardSize(m_panelVisual.width, m_panelVisual.height);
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
  updateBackdrop(0);
  m_surface->setOpaque(false);
  m_surface->setInputRegion({});
  m_surface->discardPendingFrameCallback();

  static const wl_callback_listener listener = {.done = &PanelManager::handleCaptureCloseFrame};
  m_captureCloseFrame = wl_surface_frame(m_wlSurface);
  if (m_captureCloseFrame == nullptr || wl_callback_add_listener(m_captureCloseFrame, &listener, this) != 0) {
    kLog.warn("could not wait for the panel's clear frame; closing before capture");
    destroyPanel();
    return;
  }

  m_captureCloseTimer.start(kCaptureCloseTimeout, [this, generation] {
    if (m_destroyGeneration == generation && m_closing) {
      kLog.warn("panel clear frame timed out; closing before capture");
      destroyPanel();
    }
  });
  // The caller defers this handoff out of input dispatch. Submit the clear buffer
  // now so no intervening state-only commit can claim its frame callback.
  m_surface->renderNow();
}

void PanelManager::handleCaptureCloseFrame(void* data, wl_callback* callback, std::uint32_t /*time*/) {
  auto* self = static_cast<PanelManager*>(data);
  if (callback != self->m_captureCloseFrame) {
    return;
  }
  wl_callback_destroy(callback);
  self->m_captureCloseFrame = nullptr;
  self->m_captureCloseTimer.stop();
  const std::uint64_t generation = self->m_destroyGeneration;
  DeferredCall::callLater([self, generation] {
    if (self->m_destroyGeneration == generation && self->m_closing) {
      self->destroyPanel();
    }
  });
}

void PanelManager::destroyPanel() {
  wl_output* const attachedOutput = m_output;
  const std::string attachedBarName = m_hostBarName;
  m_captureCloseTimer.stop();
  if (m_captureCloseFrame != nullptr) {
    wl_callback_destroy(m_captureCloseFrame);
    m_captureCloseFrame = nullptr;
  }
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
  m_contentNode = nullptr;
  m_attachedRevealClipNode = nullptr;
  m_attachedRevealContentNode = nullptr;
  updateBackdrop(0);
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
  m_panelVisual = {};
  m_panelOutputInputRect.reset();
  m_panelFillWidth = false;
  m_panelFillHeight = false;
  m_detachedBackgroundOpacity = 1.0F;
  m_revealProgress = 0.0F;
  m_revealAnimation = 0;
  m_attachedRevealDirection = AttachedRevealDirection::Down;
  m_keyboardRelaxTimer.stop();
  m_sourceBarName.clear();
  m_hostBarName.clear();
  m_placementRequest = {};
  m_contentFit = {};
  m_attached = false;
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
    if (!request.hasAnchorPosition || !openNearClickEnabled(m_activePanel, panelId, m_config)) {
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

  // Pointer interactions often only affect visual state.
  // Relayout only when the scene explicitly accumulated layout invalidation.
  if (m_surface != nullptr && m_sceneRoot != nullptr && (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty())) {
    if (m_sceneRoot->layoutDirty() && m_activePanel != nullptr && !m_activePanel->deferPointerRelayout()) {
      m_surface->requestLayout();
    } else {
      m_surface->requestRedraw();
    }
  }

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
  return m_revealProgress < 0.999F;
}

bool PanelManager::isAttachedOpen() const noexcept { return isOpen() && m_attached; }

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
      if (m_surface != nullptr && m_sceneRoot != nullptr && (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty())) {
        if (m_sceneRoot->layoutDirty()) {
          m_surface->requestLayout();
        } else {
          m_surface->requestRedraw();
        }
      }
      return true;
    }
    if (m_activePanel != nullptr && m_activePanel->dismissTransientUi()) {
      if (m_surface != nullptr && m_sceneRoot != nullptr && (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty())) {
        if (m_sceneRoot->layoutDirty()) {
          m_surface->requestLayout();
        } else {
          m_surface->requestRedraw();
        }
      }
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
    if (m_surface != nullptr && m_sceneRoot != nullptr && (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty())) {
      if (m_sceneRoot->layoutDirty()) {
        m_surface->requestLayout();
      } else {
        m_surface->requestRedraw();
      }
    }
    return true;
  }

  m_inputDispatcher.keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
  if (m_surface != nullptr && m_sceneRoot != nullptr && (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty())) {
    if (m_sceneRoot->layoutDirty()) {
      m_surface->requestLayout();
    } else {
      m_surface->requestRedraw();
    }
  }
  return true;
}

void PanelManager::animateReveal() {
  const float target = m_closing ? 0.0F : 1.0F;
  if (m_revealAnimation) {
    if (m_animations.retargetSpring(m_revealAnimation, target)) {
      return;
    }
    // A finished spring may still be waiting for its completion callback this frame.
    m_animations.cancel(m_revealAnimation);
  }
  m_revealAnimation = m_animations.animate(
      m_revealProgress, target, Style::animNormal + Style::animFast, Easing::CriticallyDampedSpring,
      [this](float value) {
        m_revealProgress = std::clamp(value, 0.0F, 1.0F);
        applyReveal();
      },
      [this] {
        m_revealAnimation = 0;
        if (m_closing) {
          DeferredCall::callLater([this, gen = m_destroyGeneration] {
            if (m_closing && m_destroyGeneration == gen) {
              destroyPanel();
            }
          });
        }
      },
      m_sceneRoot.get()
  );
}

void PanelManager::applyReveal() {
  if (!m_sceneRoot) {
    return;
  }
  updateBackdrop(m_revealProgress);
  if (m_attached) {
    applyAttachedReveal();
  } else {
    applyDetachedReveal();
  }
}

void PanelManager::applyAttachedReveal() {
  if (!m_attachedRevealClipNode) {
    return;
  }

  const float w = m_sceneRoot->width();
  const float h = m_sceneRoot->height();
  const float panelW = m_panelVisual.width > 0 ? m_panelVisual.width : w;
  const float panelH = m_panelVisual.height > 0 ? m_panelVisual.height : h;
  const float travelX = (m_attachedRevealDirection == AttachedRevealDirection::Left
                         || m_attachedRevealDirection == AttachedRevealDirection::Right)
      ? panelW * (1.0F - m_revealProgress)
      : 0.0F;
  const float travelY = (m_attachedRevealDirection == AttachedRevealDirection::Up
                         || m_attachedRevealDirection == AttachedRevealDirection::Down)
      ? panelH * (1.0F - m_revealProgress)
      : 0.0F;

  float contentX = 0.0F;
  float contentY = 0.0F;
  switch (m_attachedRevealDirection) {
  case AttachedRevealDirection::Down:
    contentY = -travelY;
    break;
  case AttachedRevealDirection::Up:
    contentY = travelY;
    break;
  case AttachedRevealDirection::Right:
    contentX = -travelX;
    break;
  case AttachedRevealDirection::Left:
    contentX = travelX;
    break;
  }

  m_attachedRevealClipNode->setPosition(0.0F, 0.0F);
  m_attachedRevealClipNode->setFrameSize(w, h);

  if (m_attachedRevealContentNode != nullptr) {
    // Snap travel, not the resting layout: a half-pixel origin can otherwise jump on the last frame.
    const float scale = m_surface->effectiveBufferScale();
    m_attachedRevealContentNode->setPosition(snapToBufferPixel(contentX, scale), snapToBufferPixel(contentY, scale));
    m_attachedRevealContentNode->setFrameSize(w, h);
  }
  if (m_externalDialogActive || !m_activePanel->hasDecoration()) {
    return;
  }
  const bool vertical = m_attachedRevealDirection == AttachedRevealDirection::Right
      || m_attachedRevealDirection == AttachedRevealDirection::Left;
  const float depth = (vertical ? panelW : panelH) * m_revealProgress;
  const float radius = Style::scaledRadiusXl(m_activePanel->contentScale());
  // Bar recreation can replace the wl_surface without changing the output or bar name.
  const auto* host = hostSurface();
  if (host && m_attachedPanelBarSettledCallback(m_output, m_hostBarName)) {
    m_layerSurface->setPanelMaterial(
        host->wlSurface(), m_panelVisual.x, m_panelVisual.y, panelW, panelH, radius, depth
    );
  } else if (depth > 0) {
    auto material = shell::sharedMaterial(m_config->config().shell.material);
    // The compositor joins a body that touches the screen frame or the display edge, as it does for bars.
    material.detached = !m_hostBarName.empty();
    material.concave = true;
    material.edge = static_cast<int>(m_attachedRevealDirection);
    material.x = m_panelVisual.x + std::max(0.0F, contentX);
    material.y = m_panelVisual.y + std::max(0.0F, contentY);
    material.width = vertical ? depth : panelW;
    material.height = vertical ? panelH : depth;
    material.radii = radius;
    m_layerSurface->setMaterial(material);
  } else {
    m_layerSurface->clearMaterial();
  }
}

void PanelManager::applyDetachedReveal() {
  if (m_externalDialogActive) {
    return;
  }
  // The fitted card can be off-center within its surface. Scale both layers about the card center.
  const float scale = std::lerp(0.92F, 1.0F, m_revealProgress);
  const auto& card = m_panelVisual;
  m_sceneRoot->setTransformOrigin(card.x + card.width * 0.5F, card.y + card.height * 0.5F);
  m_sceneRoot->setScale(scale);
  m_sceneRoot->setOpacity(m_revealProgress);
  if (!m_activePanel->hasDecoration()) {
    return;
  }
  if (m_revealProgress == 0.0F) {
    m_layerSurface->clearMaterial();
    return;
  }
  const float inset = (1.0F - scale) * 0.5F;
  shell::panel_surface::setMaterial(
      *m_layerSurface, *m_config, m_detachedBackgroundOpacity, m_activePanel->contentScale() * scale,
      {card.x + card.width * inset, card.y + card.height * inset, card.width * scale, card.height * scale},
      m_revealProgress
  );
}

void PanelManager::startAttachedOpenAnimation() {
  if (!m_attachedOpenAnimationPending || !m_attached || m_attachedRevealClipNode == nullptr || m_closing) {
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
  const float opacity = m_attached ? m_config->config().shell.material.backgroundOpacity : m_detachedBackgroundOpacity;
  m_activePanel->setPanelCardOpacity(shell::panel_surface::cardOpacity(m_config, opacity));
}

void PanelManager::onConfigReloaded() {
  m_persistentHost.onConfigReloaded();
  if (!isOpen() || m_config == nullptr || m_activePanel == nullptr) {
    return;
  }
  if (m_hostBarName.empty() && m_layerSurface != nullptr) {
    const LayerShellLayer panelLayer = resolveFloatingPanelLayer(m_activePanelId, *m_activePanel);
    if (panelLayer != m_panelLayer) {
      m_layerSurface->setLayer(panelLayer);
      m_panelLayer = panelLayer;
    }
  }

  if (m_attached) {
    const auto bars = m_barSlotsProvider(m_output);
    const auto host = std::ranges::find(bars, m_hostBarName, [](const auto& bar) { return bar.config->name; });
    if (host != bars.end()) {
      // The reload may have replaced the bar's surface.
      m_attachedPanelStateCallback(m_output, m_hostBarName, true);
      onAttachedBarLayerChanged(m_output, m_hostBarName, host->config->layer);
    }
    if (const auto* output = m_platform->findOutputByWl(m_output); output && output->hasUsableGeometry()) {
      measureOutput();
      const auto placement = panel_placement::resolve(m_placementRequest, bars);
      // Follow the original host only. A panel does not jump to another bar while it is open.
      if (placement.attached() && placement.hostBar == m_hostBarName) {
        adoptPlacement(placement);
        const auto& rect = placement.rect;
        m_panelVisual.width = std::min(m_panelVisual.width, static_cast<float>(rect.width));
        m_panelVisual.height = std::min(m_panelVisual.height, static_cast<float>(rect.height));
        m_layerSurface->setAnchorAndSize(
            placement.anchor, static_cast<std::uint32_t>(rect.width), static_cast<std::uint32_t>(rect.height)
        );
        m_layerSurface->setMargins(
            placement.marginTop, placement.marginRight, placement.marginBottom, placement.marginLeft
        );
      }
    }
    setCardSize(m_panelVisual.width, m_panelVisual.height);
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

    Node* sceneParent = m_sceneRoot.get();
    if (m_attached) {
      auto revealClip = ui::node({});
      revealClip->setClipChildren(true);
      m_attachedRevealClipNode = m_sceneRoot->addChild(std::move(revealClip));

      auto revealContent = ui::node({});
      m_attachedRevealContentNode = m_attachedRevealClipNode->addChild(std::move(revealContent));
      sceneParent = m_attachedRevealContentNode;
    } else {
      m_detachedBackgroundOpacity = activeDetachedBackgroundOpacity();
    }

    if (m_activePanel->hasDecoration()) {
      m_paletteConn = paletteChanged().connect([this] { applyReveal(); });
    }

    // Create panel content inside a wrapper node for staggered fade-in
    auto contentWrapper = ui::node({});
    m_contentNode = contentWrapper.get();
    m_activePanel->setAnimationManager(&m_animations);
    updateCardOpacity();
    m_activePanel->create();
    m_activePanel->onOpen(m_pendingOpenContext);
    m_pendingOpenContext.clear();
    if (m_activePanel->root() != nullptr) {
      contentWrapper->addChild(m_activePanel->releaseRoot());
    }
    sceneParent->addChild(std::move(contentWrapper));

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

    if (m_attached) {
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
  if (m_attachedRevealContentNode != nullptr) {
    m_attachedRevealContentNode->setFrameSize(w, h);
  }

  // Fill the configured extent or shrink a fixed card to fit a smaller surface.
  if (!m_attached) {
    const auto fitAxis = [this](CardAxis& slot, int available, bool fill, float& visual) {
      const int room = std::max(1, available);
      if (m_contentFit.enabled) {
        slot.extent = std::min(slot.extent, room);
      }
      visual = fill ? static_cast<float>(room) : std::min(visual, static_cast<float>(room));
    };
    fitAxis(m_contentFit.x, static_cast<int>(width), m_panelFillWidth, m_panelVisual.width);
    fitAxis(m_contentFit.y, static_cast<int>(height), m_panelFillHeight, m_panelVisual.height);
    if (m_surface != nullptr) {
      m_surface->setInputRegion({InputRect::fromLayout(m_panelVisual)});
    }
  }

  applyReveal();

  placePanelChrome();
  {
    UiPhaseScope updatePhase(UiPhase::Update);
    m_activePanel->update(renderer);
  }
  {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    layoutActivePanel(renderer, true, nullptr);
  }
  applyPendingPanelFocus();
  if (m_pointerInside && (m_activePanel == nullptr || !m_activePanel->ignorePointerEvent())) {
    m_inputDispatcher.syncPointerHover();
  }
}

void PanelManager::placePanelChrome() {
  if (m_activePanel == nullptr || m_sceneRoot == nullptr) {
    return;
  }
  const float w = m_sceneRoot->width();
  const float h = m_sceneRoot->height();
  const auto panelX = m_panelVisual.x;
  const auto panelY = m_panelVisual.y;
  const float panelW = m_panelVisual.width > 0 ? m_panelVisual.width : w;
  const float panelH = m_panelVisual.height > 0 ? m_panelVisual.height : h;
  const float kPadding = m_activePanel->hasDecoration() ? m_activePanel->contentScale() * Style::panelPadding : 0.0F;
  // Lay out at the destination size once. Only the clip and decoration move during the transition.
  const auto inner = [kPadding](float size) { return std::max(0.0F, size - 2 * kPadding); };
  const float innerW = inner(panelW);
  const float innerH = inner(panelH);
  const bool hasTarget = m_contentFit.x.target > 0.0F;
  m_contentWidth = hasTarget ? inner(m_contentFit.x.target) : innerW;
  m_contentHeight = hasTarget ? inner(m_contentFit.y.target) : innerH;
  if (m_contentNode != nullptr) {
    m_contentNode->setClipChildren(m_contentFit.enabled);
    m_contentNode->setPosition(panelX + kPadding, panelY + kPadding);
    m_contentNode->setFrameSize(innerW, innerH);
    if (hasTarget && m_activePanel->root()) {
      const auto target = m_contentFit.bounds(m_contentFit.x.target, m_contentFit.y.target);
      m_activePanel->root()->setPosition(target.x - panelX, m_activePanel->viewTransition() ? target.y - panelY : 0.0F);
    }
  }
}

void PanelManager::finishCollapse() {
  if (auto* collapse = std::exchange(m_contentFit.collapse, nullptr)) {
    collapse->finish();
    m_contentNode->removeChild(collapse);
  }
}

void PanelManager::layoutActivePanel(Renderer& renderer, bool contentUpdated, std::unique_ptr<Node> previous) {
  if (m_contentFit.enabled) {
    auto& fit = m_contentFit;
    const auto [w, h] = panel_resize::measure(
        *m_activePanel, renderer, static_cast<float>(fit.x.extent), static_cast<float>(fit.y.extent)
    );
    auto* views = m_activePanel->viewTransition();
    const bool switching = views && views->phase == Panel::ViewTransition::Phase::Pending;
    if (fit.x.target != w || fit.y.target != h || switching) {
      const float fromW = m_panelVisual.width;
      const float fromH = m_panelVisual.height;
      if (views) {
        views->preservePosition(fit.bounds(fit.x.target, fit.y.target), fit.bounds(w, h));
      }
      // Layout-only frames follow controls that already animate their own height.
      const bool animate = fit.y.target != 0 && (w != fromW || (h != fromH && contentUpdated));
      fit.x.target = w;
      fit.y.target = h;
      placePanelChrome();
      if (!views || switching) {
        m_animations.cancel(fit.animation);
        finishCollapse();
        const auto resize = [this, fromW, fromH](float t) {
          setCardSize(std::lerp(fromW, m_contentFit.x.target, t), std::lerp(fromH, m_contentFit.y.target, t));
          if (m_contentFit.collapse) {
            m_contentFit.collapse->apply(t);
          }
        };
        if (views) {
          fit.animation = panel_resize::animateViewChange(m_animations, *views, resize, [this] { refresh(); });
        } else if (animate) {
          if (previous && w == fromW && h < fromH) {
            fit.collapse = panel_resize::Collapse::attach(*m_contentNode, *m_activePanel->root(), std::move(previous));
          }
          fit.animation = m_animations.animate(
              0, 1, Style::animNormal + Style::animFast, Easing::EaseInOutQuad, resize, [this] { finishCollapse(); },
              m_sceneRoot.get()
          );
        } else {
          setCardSize(w, h);
        }
      }
    }
  }
  m_activePanel->layout(renderer, m_contentWidth, m_contentHeight);
}

void PanelManager::setCardSize(float width, float height) {
  const auto& fit = m_contentFit;
  m_panelVisual = fit.bounds(width, height);
  auto region = InputRect::fromLayout(m_panelVisual);
  if (m_surface && !m_externalDialogActive) {
    m_surface->setInputRegion({region});
  }
  if (m_panelOutputInputRect) {
    region.x += fit.x.origin;
    region.y += fit.y.origin;
    m_panelOutputInputRect = region;
    if (m_output) {
      m_clickShield.setPanelInputRect(m_output, *m_panelOutputInputRect);
    }
  }
  applyReveal();
  placePanelChrome();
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
    if (needsLayout && m_contentFit.enabled && m_contentNode) {
      previous =
          panel_resize::beforeUpdate(*m_renderContext, m_surface->renderTarget(), *m_activePanel, *m_contentNode);
    }
    UiPhaseScope updatePhase(UiPhase::Update);
    m_activePanel->update(renderer);
  }
  if (needsLayout) {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    if (m_activePanel != nullptr) {
      layoutActivePanel(renderer, needsUpdate, std::move(previous));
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

  ipc.bind(pollen::desktop::cli::msg::settingsOpen, [this](const IpcService::Args& args) -> IpcService::Result {
    openSettingsWindow(args.joinedRemaining);
    return {};
  });

  ipc.bind(
      pollen::desktop::cli::msg::settingsOpenWidget, [this, &ipc](const IpcService::Args& args) -> IpcService::Result {
        const auto& parts = args.positionals;
        std::string barName;
        std::string widgetName;
        if (parts.size() == 2) {
          barName = parts[0];
          widgetName = parts[1];
        } else if (parts.empty()) {
          // Invoked from a bar widget gesture: the widget is the implicit target.
          const auto& context = ipc.invocationContext();
          if (!context.has_value() || context->widgetName.empty()) {
            return std::unexpected(
                "settings-open-widget needs <bar-name> <widget-name> unless invoked from a bar widget"
            );
          }
          barName = context->barName;
          widgetName = context->widgetName;
        } else {
          return std::unexpected("settings-open-widget takes either no arguments or <bar-name> <widget-name>");
        }

        if (!m_openWidgetSettings) {
          return std::unexpected("settings window unavailable");
        }
        if (isOpen()) {
          closePanel();
        }
        m_openWidgetSettings(std::move(barName), std::move(widgetName));
        return {};
      }
  );

  ipc.bind(pollen::desktop::cli::msg::settingsOpenPlugin, [this](const IpcService::Args& args) -> IpcService::Result {
    const std::string pluginId(args.positionals.front());
    if (!scripting::isValidPluginId(pluginId)) {
      return std::unexpected(std::format("\"{}\" is not a plugin id (expected author/plugin)", pluginId));
    }

    if (!m_openPluginSettings) {
      return std::unexpected("settings window unavailable");
    }
    if (!openPluginSettings(pluginId)) {
      return std::unexpected(std::format("plugin \"{}\" is not enabled or has no settings", pluginId));
    }
    return {};
  });

  ipc.bind(pollen::desktop::cli::msg::settingsClose, [this](const IpcService::Args&) -> IpcService::Result {
    closeSettingsWindow();
    return {};
  });

  ipc.bind(pollen::desktop::cli::msg::settingsToggle, [this](const IpcService::Args& args) -> IpcService::Result {
    toggleSettingsWindow(args.joinedRemaining);
    return {};
  });
}
