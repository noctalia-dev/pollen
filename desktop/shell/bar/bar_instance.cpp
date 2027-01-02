#include "shell/bar/bar_instance.h"

#include "cli/schema_msg.h"
#include "config/config_service.h"
#include "config/widget_settings_registry.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "render/render_context.h"
#include "shell/bar/bar_context.h"
#include "shell/bar/bar_hit_test.h"
#include "shell/bar/bar_surface_geometry.h"
#include "shell/bar/bar_widgets.h"
#include "shell/bar/reorder_geometry.h"
#include "shell/bar/section_layout.h"
#include "shell/bar/widget_reorder.h"
#include "shell/controls/reorder.h"
#include "shell/panel/attached_panel_context.h"
#include "shell/panel/panel_manager.h"
#include "shell/smart_auto_hide.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/tooltip/tooltip_placement.h"
#include "shell/wayland/foreign_toplevels.h"
#include "shell/wayland/layer_config.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/layer_shell.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <linux/input-event-codes.h>
#include <utility>

namespace {
  constexpr Logger kLog("bar");
  constexpr float kAutoHideSlideExtraPx = 4.0F;
  constexpr float kSettledThreshold = 0.999F;

  void addEditPlaceholders(std::array<BarLane, 3>& lanes) {
    const auto types = settings::widgetTypes();
    for (const auto& lane : lanes) {
      for (const auto& widget : lane.widgets) {
        const std::string_view type = widget->actionContext().widgetType;
        // A spacer is blank on purpose, and the debug indicator has no lane entry to edit.
        if (!widget->laneIndex() || type == "spacer") {
          continue;
        }
        const auto info = std::ranges::find(types, type, &settings::WidgetTypeInfo::type);
        widget->addEditPlaceholder(info != types.end() ? std::string_view(info->icon) : "apps");
      }
    }
  }

  std::uint32_t positionToAnchor(const std::string& position) {
    if (position == "bottom") {
      return LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right;
    }
    if (position == "left") {
      return LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left;
    }
    if (position == "right") {
      return LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Right;
    }
    // Default: top
    return LayerShellAnchor::Top | LayerShellAnchor::Left | LayerShellAnchor::Right;
  }

  void clearChildren(Node* node) {
    if (node == nullptr) {
      return;
    }
    while (!node->children().empty()) {
      node->removeChild(node->children().back().get());
    }
  }
} // namespace

BarInstance::BarInstance(const BarContext& context, const WaylandOutput& onOutput, std::size_t index, BarConfig config)
    : outputName(onOutput.name), output(onOutput.output), barIndex(index), barConfig(std::move(config)),
      m_context(context), m_outputLogicalX(onOutput.logicalX), m_outputLogicalY(onOutput.logicalY),
      m_outputLogicalWidth(onOutput.effectiveLogicalWidth()), m_outputLogicalHeight(onOutput.effectiveLogicalHeight()) {
}

BarInstance::~BarInstance() {
  if (m_hasMinimizeTargets) {
    m_context.wayland.extension<ForeignToplevels>().management().setMinimizeTargets(surface->wlSurface(), output, {});
  }
  // The dispatcher dies before the scene, so it cannot report the hovered area's destruction.
  if (surface) {
    TooltipManager::instance().forceDestroyForParent(surface->layerSurface());
  }
}

bool BarInstance::createSurface(const WaylandOutput& onOutput) {
  createBarWidgets(*this, m_context);
  const auto surfaceSpec = computeBarSurfaceSpec(barConfig, inwardOutset);

  kLog.info(
      "creating #{} \"{}\" on {} ({}), thickness={} position={} reserve_space={} exclusive_zone={}", barIndex,
      barConfig.name, onOutput.connectorName, onOutput.description, barConfig.thickness, barConfig.position,
      barConfig.reserveSpace, surfaceSpec.exclusiveZone
  );

  auto surfaceConfig = LayerSurfaceConfig{
      .nameSpace = "pollen-bar-" + barConfig.name,
      .layer = effectiveLayer(),
      .anchor = positionToAnchor(barConfig.position),
      .width = surfaceSpec.surfaceWidth,
      .height = surfaceSpec.surfaceHeight,
      .exclusiveZone = barConfig.fitContent ? 0 : surfaceSpec.exclusiveZone,
      .marginTop = surfaceSpec.marginTop,
      .marginRight = surfaceSpec.marginRight,
      .marginBottom = surfaceSpec.marginBottom,
      .marginLeft = surfaceSpec.marginLeft,
      .defaultHeight = surfaceSpec.surfaceHeight,
  };

  surface = std::make_unique<LayerSurface>(m_context.wayland, std::move(surfaceConfig));
  surface->setRenderContext(&m_context.renderContext);
  surface->setConfigureCallback([this](std::uint32_t width, std::uint32_t height) { buildScene(width, height); });
  surface->setPrepareFrameCallback([this](bool needsUpdate, bool needsLayout) {
    prepareFrame(needsUpdate, needsLayout);
  });
  surface->setFrameTickCallback([this](float deltaMs) { tick(deltaMs); });
  surface->setAnimationManager(&animations);

  if (!surface->initialize(onOutput.output)) {
    kLog.warn("failed to initialize surface for output {}", onOutput.name);
    return false;
  }
  syncLayer();
  return true;
}

void BarInstance::rebuildContents(const BarConfig& newConfig) {
  reorder.reset();
  const bool restartHideDelay = m_autoHideDelayTimer.active() && barConfig.autoHideDelayMs != newConfig.autoHideDelayMs;
  if (restartHideDelay) {
    m_autoHideDelayTimer.stop();
  }

  for (const auto& lane : lanes) {
    for (const auto& widget : lane.widgets) {
      widget->setAttachedPopup(std::nullopt);
    }
  }
  // Drop any pointer hover/capture state pointing into the widgets we're about
  // to destroy. Hover will be re-acquired on the next pointer motion.
  inputDispatcher.pointerLeave();

  barConfig = newConfig;

  // Widgets release their root into the section on creation, so the section owns those nodes.
  // Popup teardown may still touch its anchor. Destroy widgets before their nodes, as on output removal.
  for (auto& lane : lanes) {
    lane.widgets.clear();
  }
  for (auto& lane : lanes) {
    clearChildren(lane.section);
    lane.runs.clear();
  }

  // Refresh section-level layout knobs that may have changed (gap; direction
  // doesn't change because position is part of the surface-fields gate).
  for (auto& lane : lanes) {
    if (lane.section != nullptr) {
      lane.section->setGap(static_cast<float>(barConfig.widgetSpacing));
    }
  }

  const int previousOutset = inwardOutset;
  createBarWidgets(*this, m_context);
  mountBarWidgets(*this, m_context);

  if (previousOutset != inwardOutset) {
    const auto spec = computeBarSurfaceSpec(newConfig, inwardOutset);
    surface->requestSize(spec.surfaceWidth, spec.surfaceHeight);
  }
  if (sceneRoot) {
    prepareFrame(true, true);
    syncChrome();
    surface->requestRedraw();
  }
  if (restartHideDelay && !pointer.inside && attachedPopupCount == 0 && pointerHideAllowed()) {
    scheduleHide(barConfig.pointerHideDelayMs());
  }
}

bool BarInstance::matchesGeometry(const WaylandOutput& outputInfo) const {
  return m_outputLogicalX == outputInfo.logicalX
      && m_outputLogicalY == outputInfo.logicalY
      && m_outputLogicalWidth == outputInfo.effectiveLogicalWidth()
      && m_outputLogicalHeight == outputInfo.effectiveLogicalHeight();
}

std::pair<float, float> BarInstance::originOnOutput(const WaylandOutput& outputInfo) const {
  const std::uint32_t anchor = surface->anchor();
  const bool aTop = (anchor & LayerShellAnchor::Top) != 0;
  const bool aBottom = (anchor & LayerShellAnchor::Bottom) != 0;
  const bool aLeft = (anchor & LayerShellAnchor::Left) != 0;
  const bool aRight = (anchor & LayerShellAnchor::Right) != 0;
  const auto mTop = static_cast<float>(surface->marginTop());
  const auto mRight = static_cast<float>(surface->marginRight());
  const auto mBottom = static_cast<float>(surface->marginBottom());
  const auto mLeft = static_cast<float>(surface->marginLeft());
  const auto surfW = static_cast<float>(surface->width());
  const auto surfH = static_cast<float>(surface->height());
  const auto outputW = static_cast<float>(outputInfo.effectiveLogicalWidth());
  const auto outputH = static_cast<float>(outputInfo.effectiveLogicalHeight());

  float x = mLeft;
  float y = mTop;
  if (aRight && !aLeft) {
    x = std::max(0.0F, outputW - mRight - surfW);
  }

  if (aBottom && !aTop) {
    y = std::max(0.0F, outputH - mBottom - surfH);
  }
  return {x, y};
}

std::pair<float, float> BarInstance::toOutputLocal(float surfaceX, float surfaceY) const {
  if (const auto* info = m_context.wayland.outputs().find(output); info != nullptr && info->hasUsableGeometry()) {
    const auto [x, y] = originOnOutput(*info);
    return {surfaceX + x, surfaceY + y};
  }
  return {surfaceX, surfaceY};
}

void BarInstance::openPanelAt(
    float surfaceX, float surfaceY, std::string_view panelId, std::string_view context, bool toggle
) {
  auto& panelManager = PanelManager::instance();
  const auto [anchorX, anchorY] = toOutputLocal(surfaceX, surfaceY);
  const PanelOpenRequest request{
      .output = output,
      .anchorX = anchorX,
      .anchorY = anchorY,
      .hasAnchorPosition = true,
      .context = context,
      .sourceBarName = barConfig.name,
  };
  if (toggle) {
    panelManager.togglePanel(std::string(panelId), request);
  } else if (panelId == "control-center") {
    panelManager.showPanel("control-center", request);
  } else {
    panelManager.openPanel(std::string(panelId), request);
  }
}

std::optional<LayerPopupParentContext> BarInstance::popupParentContext() const noexcept {
  auto* layerSurface = surface->layerSurface();
  const auto width = surface->width();
  const auto height = surface->height();
  if (layerSurface == nullptr || width == 0 || height == 0) {
    return std::nullopt;
  }

  return LayerPopupParentContext{
      .surface = surface->wlSurface(),
      .attach = LayerShell::popupAttach(layerSurface),
      .output = output,
      .width = width,
      .height = height,
  };
}

bool BarInstance::effectivelyVisible() const noexcept {
  return (!barConfig.isAutoHideEnabled() && m_slideRoot == nullptr) || m_hideOpacity > 0.5F;
}

bool BarInstance::contentVisuallyShown() const noexcept {
  if (body.width <= 0 || body.height <= 0) {
    return false;
  }
  constexpr float kShownThreshold = 0.02F;
  return (!barConfig.isAutoHideEnabled() && m_slideRoot == nullptr) || m_hideOpacity > kShownThreshold;
}

bool BarInstance::acceptsPointerInput() const noexcept {
  return !m_context.desktopEditing() && !m_released && body.width > 0 && body.height > 0;
}

bool BarInstance::waitsForEdgeTrigger() const noexcept {
  return barConfig.isAutoHideEnabled()
      && !pointer.inside
      && attachedPopupCount == 0
      && m_hideOpacity <= 0.5F
      // The pointer may return to the body, not just the edge, while a hide is pending.
      && !m_autoHideDelayTimer.active()
      && !m_smartPinnedVisible;
}

bool BarInstance::reservesExclusiveZone() const noexcept {
  return body.width > 0
      && body.height > 0
      && barShouldReserveExclusiveZone(barConfig, m_released, contentVisuallyShown());
}

bool BarInstance::canHostPanel() const noexcept {
  return barConfig.enabled
      && surface->wlSurface() != nullptr
      && !m_released
      && (barConfig.isAutoHideEnabled() || effectivelyVisible());
}

LayerShellLayer BarInstance::restingLayer() const {
  return barConfig.layer == "auto" ? LayerShellLayer::Top : layerShellLayerFromConfig(barConfig.layer);
}

LayerShellLayer BarInstance::effectiveLayer() const {
  if (m_context.desktopEditing()
      || (barConfig.layer == "auto" && (m_attachedPanelOpen || m_autoLayerDemotionPending))) {
    return LayerShellLayer::Overlay;
  }
  return restingLayer();
}

void BarInstance::syncLayer() {
  const auto layer = effectiveLayer();
  surface->setLayer(layer);
  if (layer == LayerShellLayer::Top || m_context.desktopEditing()) {
    m_context.barRaised(output);
  }
}

void BarInstance::syncDesktopEditing() {
  reorder.reset();
  for (const auto& lane : lanes) {
    for (const auto& widget : lane.widgets) {
      widget->removeEditPlaceholder();
    }
  }
  if (m_context.desktopEditing()) {
    clearPointerState();
    hover.collapse();
    reveal();
    // A bar already on Overlay only moves above the editor on a layer change.
    surface->setLayer(LayerShellLayer::Top);
  } else {
    resyncPointer();
    hideIfIdle();
  }
  surface->requestLayout();
  syncInputRegion();
  syncLayer();
}

void BarInstance::setLayerPolicy(std::string_view layer) {
  barConfig.layer = layer;
  if (layer != "auto") {
    m_autoLayerDemotionPending = false;
    ++m_autoLayerTransitionGeneration;
  }
  syncLayer();
}

void BarInstance::setIpcVisible(bool visible) {
  m_released = !visible;
  if (!visible) {
    if (reorder) {
      reorder->cancel();
    }
    clearPointerState();
  }
  syncInputRegion();
  if (barConfig.isAutoHideEnabled()) {
    if (visible) {
      reveal();
    } else {
      hide(true);
    }
  } else if (m_slideRoot != nullptr) {
    m_slideRoot->setOpacity(1.0F);
    animateSlide(visible);
  }
  syncChrome();
}

void BarInstance::setAutoHide(BarAutoHide mode) {
  m_released = false;
  stopSlide();

  barConfig.autoHide = mode;

  if (barConfig.isAutoHideEnabled()) {
    applySurfaceSpec();
    if (m_slideRoot != nullptr) {
      m_slideRoot->setOpacity(1.0F);
    }
    if (pointer.inside || attachedPopupCount > 0 || autoHideSuppressed()) {
      reveal();
    } else {
      hide(true);
    }
    return;
  }

  applySurfaceSpec();
  setIpcVisible(true);
}

void BarInstance::setAttachedPanelOpen(bool open) {
  if (m_attachedPanelOpen == open) {
    return;
  }
  m_attachedPanelOpen = open;
  if (!open && m_panelLead) {
    reveal(); // The panel went without finishing its animation.
  }
  m_autoLayerDemotionPending = false;
  ++m_autoLayerTransitionGeneration;
  if (barConfig.layer != "auto") {
    return;
  }
  if (!open && barConfig.isAutoHideEnabled() && m_hideOpacity > 0.0F) {
    const bool shouldHide = !autoHideSuppressed() && pointerHideAllowed() && !pointer.inside && attachedPopupCount == 0;
    if (shouldHide || m_hideOpacity < 1.0F) {
      m_autoLayerDemotionPending = true;
      if (shouldHide) {
        hide();
      } else {
        reveal();
      }
      return;
    }
  }
  syncLayer();
}

void BarInstance::setAttachedPopupOpen(bool open) {
  if (open) {
    ++attachedPopupCount;
    syncInputRegion();
    surface->requestRedraw();
    return;
  }
  if (attachedPopupCount > 0) {
    --attachedPopupCount;
  }
  if (attachedPopupCount == 0) {
    syncInputRegion();
  }
}

void BarInstance::toggleReserveSpace() {
  barConfig.reserveSpace = !barConfig.reserveSpace;
  syncExclusiveZone();
}

void BarInstance::reveal() {
  if (!m_released && barConfig.isAutoHideEnabled() && m_slideRoot) {
    animateSlide(true);
  }
}

void BarInstance::scheduleHide(std::int32_t delayMs) {
  if (m_autoHideDelayTimer.active()) {
    return;
  }
  m_autoHideDelayTimer.start(std::chrono::milliseconds(delayMs), [this] {
    if (!pointer.inside && attachedPopupCount == 0 && pointerHideAllowed() && !autoHideSuppressed()) {
      hide(true);
    }
  });
}

void BarInstance::hide(bool immediate) {
  if (!m_released && m_smartPinnedVisible) {
    return;
  }
  if (!immediate) {
    if (m_autoHideDelayTimer.active()) {
      return;
    }
    if (barConfig.autoHide == BarAutoHide::On && barConfig.autoHideDelayMs > 0) {
      scheduleHide(barConfig.autoHideDelayMs);
      return;
    }
  }
  animateSlide(false);
}

void BarInstance::animateSlide(bool visible) {
  m_autoHideDelayTimer.stop();
  ++m_autoLayerTransitionGeneration;
  m_panelLead.reset();
  const float target = visible ? 1.0F : 0.0F;
  if (!m_slideId || !animations.retargetSpring(m_slideId, target)) {
    if (m_slideId) {
      animations.cancel(m_slideId);
    }
    const auto complete = [this] {
      m_slideId = 0;
      syncSlide();
      syncInputRegion();
      syncChrome();
      surface->requestRedraw();
      finishAutoLayerTransition();
      if (m_hideOpacity == 1.0F && barConfig.isAutoHideEnabled()) {
        if (pointer.inside && attachedPopupCount == 0) {
          inputDispatcher.syncPointerHover();
        }
        PanelManager::instance().onAttachedBarRevealSettled(output, barConfig.name);
      }
    };
    if (visible && m_hideOpacity >= kSettledThreshold) {
      m_hideOpacity = 1.0F;
      complete();
      return;
    }
    m_slideId = animations.animateSpring(
        {m_hideOpacity}, target, kLayoutSpring, [this](float v) { setHideOpacity(v); }, complete, m_slideRoot
    );
  }
  syncInputRegion();
  syncChrome();
  surface->requestRedraw();
}

void BarInstance::stopSlide() {
  m_autoHideDelayTimer.stop();
  ++m_autoLayerTransitionGeneration;
  if (m_slideId) {
    animations.cancel(m_slideId);
    m_slideId = 0;
  }
  m_panelLead.reset();
}

bool BarInstance::hidesWithPanel() const noexcept {
  const bool delayed = barConfig.autoHide == BarAutoHide::On && barConfig.autoHideDelayMs > 0;
  return pointerHideAllowed() && !delayed && !pointer.inside && attachedPopupCount == 0 && hoverPopupCount == 0;
}

void BarInstance::followPanel(float progress, bool opening) {
  if (m_released || !barConfig.isAutoHideEnabled() || m_slideRoot == nullptr) {
    return;
  }
  if (!m_panelLead || m_panelLead->opening != opening) {
    const bool moves = opening ? progress < 1.0F && m_hideOpacity < kSettledThreshold
                               : progress > 0.0F && m_hideOpacity > 0.0F && hidesWithPanel();
    if (!moves) {
      if (m_panelLead) {
        reveal(); // The panel turned around, but the bar has to stay.
      }
      return;
    }
    stopSlide();
    m_panelLead = {.progress = progress, .hideOpacity = m_hideOpacity, .opening = opening};
  }

  const auto [startProgress, startOpacity, _] = *m_panelLead;
  const float t = opening ? (progress - startProgress) / (1.0F - startProgress) : 1.0F - progress / startProgress;
  const bool finished = progress == (opening ? 1.0F : 0.0F);
  if (finished) {
    m_panelLead.reset();
  }
  setHideOpacity(std::lerp(startOpacity, opening ? 1.0F : 0.0F, std::clamp(t, 0.0F, 1.0F)));
  syncInputRegion();
  if (finished) {
    if (pointer.inside && attachedPopupCount == 0) {
      inputDispatcher.syncPointerHover();
    }
    finishAutoLayerTransition();
  }
  surface->requestRedraw();
}

std::optional<BarSlide> BarInstance::panelSlide() const noexcept {
  if (!m_panelLead) {
    return std::nullopt;
  }
  return BarSlide{
      .offset = std::abs(m_slideHiddenDx + m_slideHiddenDy) * (1.0F - m_hideOpacity),
      .overlap = static_cast<float>(barConfig.bodyThickness()) * 0.5F,
  };
}

bool BarInstance::pointerHideAllowed() const noexcept {
  return !m_context.desktopEditing()
      && barConfig.isAutoHideEnabled()
      && (barConfig.autoHide != BarAutoHide::Smart || !m_smartPinnedVisible);
}

bool BarInstance::autoHideSuppressed() const {
  return m_context.desktopEditing() || hoverPopupCount > 0 || m_context.autoHideSuppressed(*this);
}

void BarInstance::hideIfIdle() {
  if (pointerHideAllowed()
      && !pointer.inside
      && attachedPopupCount == 0
      && !autoHideSuppressed()
      && m_hideOpacity > 0.001F) {
    hide();
  }
}

void BarInstance::syncSmartAutoHide(bool workspacePeekActive) {
  if (!barConfig.enabled || barConfig.autoHide != BarAutoHide::Smart) {
    return;
  }

  const bool wantsPinned = shell::smart_auto_hide::smartWantsPinnedVisible(m_context.platform, output);
  const bool pinnedChanged = wantsPinned != m_smartPinnedVisible;
  m_smartPinnedVisible = wantsPinned;

  bool needsRedraw = pinnedChanged;
  if (wantsPinned) {
    if (m_hideOpacity < 1.0F || pinnedChanged) {
      reveal();
      syncInputRegion();
      syncChrome();
      needsRedraw = true;
    }
  } else if (
      !pointer.inside
      && attachedPopupCount == 0
      && !autoHideSuppressed()
      && (m_hideOpacity > 0.0F || pinnedChanged)
      && (!barConfig.showOnWorkspaceSwitch || !workspacePeekActive)
  ) {
    // A repeated evaluation must not cut a pending pointer delay short.
    hide(pinnedChanged);
    needsRedraw = true;
  }

  if (needsRedraw) {
    surface->requestRedraw();
  }
}

void BarInstance::setHideOpacity(float opacity) {
  m_hideOpacity = opacity;
  syncSlide();
  syncChrome();
}

void BarInstance::finishAutoLayerTransition() {
  // A scheduled delayed hide means the bar has not reached its final state yet.
  if (!m_autoLayerDemotionPending || m_autoHideDelayTimer.active()) {
    return;
  }
  syncSlide();
  syncInputRegion();
  syncChrome();
  m_autoLayerSettledGeneration = m_autoLayerTransitionGeneration;
  surface->requestRedraw();
  surface->requestFrameTick();
}

void BarInstance::tick(float deltaMs) {
  for (auto& lane : lanes) {
    for (auto& widget : lane.widgets) {
      if (widget->needsFrameTick()) {
        widget->onFrameTick(deltaMs);
      }
    }
  }
  if (inwardOutset > 0) {
    syncInputRegion();
  }
  syncMinimizeTargets();
  if (m_autoLayerSettledGeneration != m_autoLayerTransitionGeneration) {
    return;
  }
  m_autoLayerSettledGeneration.reset();
  // Frame work is followed by rendering, then deferred calls on the next loop iteration.
  DeferredCall::callLater([this, alive = std::weak_ptr<void>(m_aliveGuard),
                           generation = m_autoLayerTransitionGeneration] {
    if (alive.expired()
        || !m_autoLayerDemotionPending
        || m_attachedPanelOpen
        || m_autoLayerTransitionGeneration != generation) {
      return;
    }
    m_autoLayerDemotionPending = false;
    syncLayer();
  });
}

bool BarInstance::needsFrameTick() const {
  return std::ranges::any_of(lanes, [](const BarLane& lane) {
    return std::ranges::any_of(lane.widgets, [](const auto& widget) { return widget->needsFrameTick(); });
  });
}

bool BarInstance::wantsSecondTicks() const {
  return std::ranges::any_of(lanes, [](const BarLane& lane) {
    return std::ranges::any_of(lane.widgets, [](const auto& widget) { return widget->wantsSecondTicks(); });
  });
}

void BarInstance::applySurfaceSpec() {
  const auto spec = computeBarSurfaceSpec(barConfig, inwardOutset);
  surface->setMargins(spec.marginTop, spec.marginRight, spec.marginBottom, spec.marginLeft);
  surface->requestSize(spec.surfaceWidth, spec.surfaceHeight);
}

void BarInstance::syncExclusiveZone() {
  surface->setExclusiveZone(reservesExclusiveZone() ? reservedBarExclusiveZone(barConfig) : 0);
}

void BarInstance::syncChrome() {
  syncExclusiveZone();
  applyMaterial();
}

void BarInstance::syncInputRegion() {
  auto& next = m_nextInputRegion;
  next.clear();
  if (m_context.desktopEditing()
      && !m_released
      && m_hideOpacity >= kSettledThreshold
      && body.width > 0
      && body.height > 0) {
    next.push_back(body);
  } else if (acceptsPointerInput()) {
    appendBarInputRegion(*this, next);
  }
  if (inputRegion != next) {
    surface->setInputRegion(next);
    if (!inputRegion) {
      inputRegion.emplace();
    }
    inputRegion->swap(next);
  }
}

void BarInstance::syncMinimizeTargets() {
  MinimizeTargets targets;
  if (!m_released && contentVisuallyShown()) {
    for (const auto& lane : lanes) {
      for (const auto& widget : lane.widgets) {
        widget->appendMinimizeTargets(targets);
      }
    }
  }
  if (m_hasMinimizeTargets || !targets.empty()) {
    m_hasMinimizeTargets = !targets.empty();
    m_context.wayland.extension<ForeignToplevels>().management().setMinimizeTargets(
        surface->wlSurface(), output, std::move(targets)
    );
  }
}

void BarInstance::syncSlide() {
  if (m_slideRoot == nullptr) {
    return;
  }
  if (barConfig.isAutoHideEnabled() || m_released || m_hideOpacity < 0.999F) {
    const float t = 1.0F - m_hideOpacity;
    m_slideRoot->setPosition(m_slideHiddenDx * t, m_slideHiddenDy * t);
  } else {
    m_slideRoot->setPosition(0.0F, 0.0F);
  }
}

void BarInstance::applyMaterial() {
  if (contentClip == nullptr) {
    return;
  }
  const bool settled = m_hideOpacity >= kSettledThreshold;
  if (m_materialReady != settled) {
    m_materialReady = settled;
    // Let the bar commit before an open panel binds to the replacement surface.
    if (m_attachedPanelOpen) {
      DeferredCall::callLater([bar = output, name = barConfig.name] {
        PanelManager::instance().onAttachedBarRevealSettled(bar, name);
      });
    }
  }
  if (!contentVisuallyShown()) {
    surface->clearMaterial();
    return;
  }
  auto material = shell::sharedMaterial(m_context.config.config().shell.material);
  material.edge = static_cast<int>(attached_panel::revealDirection(barConfig.position));
  Node::absolutePosition(contentClip, material.x, material.y);
  material.width = contentClip->width();
  material.height = contentClip->height();
  material.radii = Style::scaledRadii(
      {static_cast<float>(barConfig.radiusTopLeft), static_cast<float>(barConfig.radiusTopRight),
       static_cast<float>(barConfig.radiusBottomRight), static_cast<float>(barConfig.radiusBottomLeft)}
  );
  material.concave = barConfig.concaveEdgeCorners;
  surface->setMaterial(material);
}

void BarInstance::buildScene(std::uint32_t width, std::uint32_t height) {
  uiAssertNotRendering("BarInstance::buildScene");
  const bool firstFrame = !sceneRoot;
  const auto w = static_cast<float>(width);
  const auto h = static_cast<float>(height);
  if (firstFrame) {
    createScene(w, h);
  }

  if (sceneRoot->width() != w || sceneRoot->height() != h) {
    reorder.reset();
  }
  sceneRoot->setSize(w, h);
  m_slideRoot->setSize(w, h);
  hoverUnderlay->setSize(w, h);

  // IPC hide also has to cross the external margin of a floating bar.
  const bool isRight = barConfig.position == "right";
  const bool isVertical = barConfig.position == "left" || isRight;
  const float travel = (isVertical ? w : h) + static_cast<float>(barEdgeLayerMargin(barConfig)) + kAutoHideSlideExtraPx;
  m_slideHiddenDx = isVertical ? (isRight ? travel : -travel) : 0.0F;
  m_slideHiddenDy = isVertical ? 0.0F : (barConfig.position == "bottom" ? travel : -travel);
  syncSlide();

  prepareFrame(firstFrame, true);
  syncChrome();
}

void BarInstance::createScene(float width, float height) {
  sceneRoot = ui::node({});
  sceneRoot->setAnimationManager(&animations);
  sceneRoot->setSize(width, height);

  auto slide = ui::node({});
  slide->setParticipatesInLayout(false);
  m_slideRoot = sceneRoot->addChild(std::move(slide));

  m_paletteConn = paletteChanged().connect([this] { applyMaterial(); });

  auto clip = ui::node({});
  clip->setClipChildren(true);
  contentClip = m_slideRoot->addChild(std::move(clip));

  auto underlay = ui::node({});
  underlay->setHitTestVisible(false);
  underlay->setSize(width, height);
  hoverUnderlay = m_slideRoot->addChild(std::move(underlay));

  const bool isVertical = barConfig.position == "left" || barConfig.position == "right";
  for (auto& lane : lanes) {
    auto slot = ui::node({});
    slot->setClipChildren(true);
    lane.slot = contentClip->addChild(std::move(slot));

    auto section = ui::flex(
        isVertical ? FlexDirection::Vertical : FlexDirection::Horizontal,
        {
            .align = FlexAlign::Center,
            .gap = static_cast<float>(barConfig.widgetSpacing),
        }
    );
    section->setMirrorInRtl(false);
    lane.section = static_cast<Flex*>(lane.slot->addChild(std::move(section)));
  }

  mountBarWidgets(*this, m_context);

  // Wire up InputDispatcher for this instance
  inputDispatcher.setSceneRoot(sceneRoot.get());
  inputDispatcher.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
    m_context.wayland.setCursorShape(serial, shape);
  });
  inputDispatcher.setHoverChangeCallback([this](InputArea* /*old*/, InputArea* next) {
    if (next != nullptr) {
      next->setTooltipPlacement(tooltipPlacementAwayFromEdge(barConfig.position));
    }
    showTooltipFor(next);
    hover.update(next);
  });

  if (barConfig.autoHide == BarAutoHide::Smart) {
    m_smartPinnedVisible = shell::smart_auto_hide::smartWantsPinnedVisible(m_context.platform, output);
  }
  m_slideRoot->setOpacity(1.0F);
  m_hideOpacity = m_released || (pointerHideAllowed() && !m_attachedPanelOpen) ? 0.0F : 1.0F;
  surface->setSceneRoot(sceneRoot.get());
}

void BarInstance::prepareFrame(bool needsUpdate, bool needsLayout) {
  if (!sceneRoot || (!needsUpdate && !needsLayout)) {
    return;
  }
  auto& target = surface->renderTarget();
  if (!target.isReady() || !m_context.renderContext.makeCurrent(target)) {
    surface->requestUpdate();
    return;
  }
  auto& renderer = target.renderer();
  if (needsUpdate) {
    for (const auto& lane : lanes) {
      for (const auto& widget : lane.widgets) {
        if (widget->root()) {
          widget->update(renderer);
        }
      }
    }
  }

  if (m_context.editMode == BarEditMode::Bars && !reorder) {
    reorder = std::make_unique<shell::reorder::Overlay>(
        *sceneRoot, barConfig.scale,
        [this](auto serial, auto shape) { m_context.wayland.setCursorShape(serial, shape); },
        [this](shell::reorder::Move move) { return pollen::desktop::bar::canMoveWidget(barConfig, move); }
    );
    addEditPlaceholders(lanes);
  }
  const auto previousBody = body;
  layoutBarSections(*this, renderer);
  if (reorder) {
    pollen::desktop::bar::syncWidgetReorder(*this);
  }
  if (body != previousBody) {
    syncChrome();
  }
  if (pointer.inside && attachedPopupCount == 0) {
    inputDispatcher.syncPointerHover();
  }
  syncInputRegion();
  syncMinimizeTargets();
}

bool BarInstance::routeToWidgets(const PointerEvent& event) {
  return std::ranges::any_of(lanes, [&event](BarLane& lane) {
    return std::ranges::any_of(lane.widgets, [&event](auto& widget) { return widget->onPointerEvent(event); });
  });
}

void BarInstance::pointerEnter(const PointerEvent& event) {
  pointer = {.inside = true, .x = static_cast<float>(event.sx), .y = static_cast<float>(event.sy)};
  inputDispatcher.pointerEnter(pointer.x, pointer.y, event.serial);
}

void BarInstance::pointerLeave() {
  clearPointerState();
  hover.collapse();
  if (pointerHideAllowed() && !autoHideSuppressed()) {
    scheduleHide(barConfig.pointerHideDelayMs());
  }
  // After scheduling: a pending hide keeps the body in the input region.
  syncInputRegion();
}

void BarInstance::pointerMotion(const PointerEvent& event) {
  pointer.x = static_cast<float>(event.sx);
  pointer.y = static_cast<float>(event.sy);
  inputDispatcher.pointerMotion(pointer.x, pointer.y, 0);
}

bool BarInstance::pointerButton(const PointerEvent& event) {
  const auto sx = static_cast<float>(event.sx);
  const auto sy = static_cast<float>(event.sy);
  pointer.x = sx;
  pointer.y = sy;
  return inputDispatcher.pointerButton(sx, sy, event.button, event.pressed, event.serial, event.time, event.touch)
      || (event.pressed && emptySpace.handleButton(*this, sx, sy, event.button, m_context.actions));
}

void BarInstance::pointerAxis(const PointerEvent& event) {
  pointer.x = static_cast<float>(event.sx);
  pointer.y = static_cast<float>(event.sy);
  if (!inputDispatcher.pointerAxis(
          pointer.x, pointer.y, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120,
          event.axisLines, event.axisGestureSerial
      )) {
    emptySpace.handleAxis(*this, event, m_context.actions);
  }
}

void BarInstance::clearPointerState() {
  pointer.inside = false;
  inputDispatcher.pointerLeave();
}

void BarInstance::resyncPointer() {
  const auto& wayland = m_context.wayland;
  wl_surface* const wlSurface = surface->wlSurface();
  pointer.inside = acceptsPointerInput()
      && wlSurface != nullptr
      && wayland.hasPointerPosition()
      && wayland.lastPointerSurface() == wlSurface;
  if (pointer.inside) {
    pointer.x = static_cast<float>(wayland.lastPointerX());
    pointer.y = static_cast<float>(wayland.lastPointerY());
    inputDispatcher.pointerEnter(pointer.x, pointer.y, wayland.lastInputSerial());
  } else {
    inputDispatcher.pointerLeave();
  }
}

void BarInstance::rearmTooltip() {
  auto* hovered = inputDispatcher.hoveredArea();
  if (!pointer.inside || hovered == nullptr) {
    return;
  }
  // Same path a real hover takes, so the usual show delay still applies: the
  // tooltip must not blink into existence the instant the panel disappears.
  showTooltipFor(hovered);
}

void BarInstance::showTooltipFor(InputArea* hoveredArea) {
  // None when the owning widget disables tooltips.
  const Widget* owner = hover.widgetFor(hoveredArea);
  const auto* middle = owner && !owner->isBarClickThrough()
      ? owner->gestureBindings().find(pollen::desktop::bar::Gesture::Middle)
      : nullptr;
  // Items such as dock icons handle middle-click before the widget's binding.
  const bool itemTakesMiddle = owner && hoveredArea != owner->outerNode() && hoveredArea->acceptsButton(BTN_MIDDLE);
  TooltipManager::instance().onBarHoverChange(
      owner != nullptr && !owner->showsTooltip() ? nullptr : hoveredArea, surface->layerSurface(), output,
      middle
          && !itemTakesMiddle
          && middle->verb == pollen::desktop::cli::msg::settingsOpenWidget.name
          && middle->args.empty()
  );
}

void BarInstance::requestDirtyFrame() {
  if (sceneRoot == nullptr) {
    return;
  }
  if (sceneRoot->layoutDirty()) {
    surface->requestLayout();
  } else if (sceneRoot->paintDirty()) {
    surface->requestRedraw();
  }
}
