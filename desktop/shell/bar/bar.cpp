#include "shell/bar/bar.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "core/timer_manager.h"
#include "core/ui_phase.h"
#include "idle/idle_inhibitor.h"
#include "ipc/ipc_service.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "scripting/plugin_registry.h"
#include "shell/bar/bar_hit_test.h"
#include "shell/bar/bar_reserved_zone.h"
#include "shell/bar/bar_surface_geometry.h"
#include "shell/bar/bar_widgets.h"
#include "shell/bar/section_layout.h"
#include "shell/bar/widget.h"
#include "shell/bar/widget_gesture_defaults.h"
#include "shell/bar/widgets/dock/widget.h"
#include "shell/panel/attached_panel_context.h"
#include "shell/panel/panel_manager.h"
#include "shell/smart_auto_hide.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/tooltip/tooltip_placement.h"
#include "shell/wayland/layer_shell.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "umbriel/compositor_platform.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <limits>
#include <linux/input-event-codes.h>
#include <optional>
#include <ranges>
#include <unordered_set>
#include <wayland-client-core.h>
#include <wayland-client-protocol.h>

namespace {

  constexpr Logger kLog("bar");
  constexpr std::chrono::milliseconds kWorkspaceRevealDebounce{80};
  constexpr std::chrono::milliseconds kWorkspacePeekHold{450};
  std::string activeWorkspaceId(const std::vector<Workspace>& workspaces) {
    for (const auto& workspace : workspaces) {
      if (workspace.active) {
        if (!workspace.id.empty()) {
          return workspace.id;
        }
        return workspace.name;
      }
    }
    return {};
  }

  // Compare resolved fields, not the raw monitor overrides: material changes
  // must not tear down the output's stack of exclusive surfaces.
  bool barConfigSurfaceFieldsEqual(const BarConfig& a, const BarConfig& b) {
    return a.name == b.name
        && a.position == b.position
        && a.enabled == b.enabled
        && a.autoHide == b.autoHide
        && a.smartAutoHide == b.smartAutoHide
        && a.reserveSpace == b.reserveSpace
        && a.layer == b.layer
        && a.thickness == b.thickness
        && a.outlineInner == b.outlineInner
        && a.outlineOuter == b.outlineOuter
        && a.fitContent == b.fitContent
        && a.marginEnds == b.marginEnds
        && a.marginEdge == b.marginEdge;
  }

  bool barSurfaceOrderRequiresRecreate(const std::vector<BarConfig>& previous, const std::vector<BarConfig>& next) {
    std::vector<std::string> preserved;
    preserved.reserve(previous.size());
    for (const auto& oldBar : previous) {
      const auto it = std::ranges::find(next, oldBar.name, &BarConfig::name);
      if (it != next.end()) {
        preserved.push_back(oldBar.name);
      }
    }

    if (preserved.size() > next.size()) {
      return true;
    }
    for (std::size_t i = 0; i < preserved.size(); ++i) {
      if (next[i].name != preserved[i]) {
        return true;
      }
    }
    return false;
  }

} // namespace

Bar::Bar() = default;

// Remove surface mappings before widget destructors can dismiss their popups.
Bar::~Bar() { closeAllInstances(); }

void Bar::initialize(const BarServices& services, std::function<bool(const BarInstance&)> autoHideSuppressed) {
  m_platform = &services.platform;
  m_config = &services.config;
  m_idleInhibitor = services.idleInhibitor;
  m_widgetFactory.emplace(services);
  m_context.emplace(
      BarContext{
          .platform = services.platform,
          .config = services.config,
          .renderContext = *services.renderContext,
          .widgetFactory = *m_widgetFactory,
          .actions = m_actionDispatcher,
          .autoHideSuppressed = std::move(autoHideSuppressed),
          .attachedPopupChanged = [this](wl_surface* surface, bool open) {
            if (open) {
              beginAttachedPopup(surface);
            } else {
              endAttachedPopup(surface);
            }
          },
      }
  );

  m_lastBars = m_config->config().bars;
  m_lastWidgets = m_config->config().widgets;
  m_lastAppIconSource = m_config->config().shell.appIconSource;
  m_lastPlugins = m_config->config().plugins;
  m_lastOutlineWidth = m_config->config().shell.material.outlineWidth;
  m_lastScreenFrame = m_config->config().shell.screenFrame;
  m_config->addReloadCallback(
      [this] {
        const auto& cfg = m_config->config();
        if (cfg.shell.appIconSource != m_lastAppIconSource) {
          m_lastAppIconSource = cfg.shell.appIconSource;
          refresh();
        }
        if (cfg.bars != m_lastBars
            || cfg.widgets != m_lastWidgets
            || cfg.plugins != m_lastPlugins
            || cfg.shell.material.outlineWidth != m_lastOutlineWidth
            || cfg.shell.screenFrame != m_lastScreenFrame) {
          reload();
        } else if (m_config->lastChange().shell) {
          for (const auto& instance : m_instances) {
            instance->applyMaterial();
          }
        }
      },
      "bar"
  );
}

void Bar::onSecondTick() {
  // Without a widget that renders seconds, a full bar update once a minute is
  // enough, so skip the other 59 ticks instead of re-laying out every surface.
  const auto minute = std::chrono::floor<std::chrono::minutes>(std::chrono::system_clock::now());
  const bool minuteChanged = minute != m_lastTickMinute;
  m_lastTickMinute = minute;
  for (auto& inst : m_instances) {
    if (!minuteChanged && !inst->wantsSecondTicks()) {
      continue;
    }
    inst->surface->requestUpdate();
  }
}

void Bar::reload() {
  if (m_config == nullptr) {
    return;
  }
  kLog.info("reloading config");
  const bool recreateForOrder = barSurfaceOrderRequiresRecreate(m_lastBars, m_config->config().bars);
  m_lastBars = m_config->config().bars;
  m_lastWidgets = m_config->config().widgets;
  m_lastPlugins = m_config->config().plugins;
  m_lastOutlineWidth = m_config->config().shell.material.outlineWidth;
  m_lastScreenFrame = m_config->config().shell.screenFrame;
  // Plugin sources and the enabled set may have changed since the last scan.
  scripting::PluginRegistry::instance().ensureScanned();

  if (recreateForOrder) {
    kLog.info("bar order changed; recreating layer-shell surfaces");
    closeAllInstances();
    if (wl_display_roundtrip(m_platform->display()) < 0) {
      const int roundtripErrno = errno;
      kLog.error(
          "Wayland roundtrip failed after destroying bar surfaces for order change: {}",
          m_platform->wayland().describeDisplayError(roundtripErrno)
      );
    }
    syncInstances();
    return;
  }

  // Look up new bar configs by name.
  std::unordered_map<std::string, std::pair<const BarConfig*, std::size_t>> newBarsByName;
  newBarsByName.reserve(m_lastBars.size());
  for (std::size_t i = 0; i < m_lastBars.size(); ++i) {
    newBarsByName[m_lastBars[i].name] = {&m_lastBars[i], i};
  }

  // Exclusive-zone geometry on an output depends on the order its bar surfaces are
  // created: bars on the same edge stack in creation order, and bars on adjacent
  // edges (e.g. top + left) compete for the shared corner the same way. Rebuilding
  // one bar's surface in place while recreating another would commit them out of
  // config order and reshuffle that geometry. So if any bar on an output needs a
  // surface recreate, recreate every bar on that output; syncInstances rebuilds
  // them in config order. Scoped per output so other monitors are untouched.
  const auto needsSurfaceRecreate = [&](const BarInstance& inst) -> bool {
    auto it = newBarsByName.find(inst.barConfig.name);
    if (it == newBarsByName.end()) {
      return true;
    }
    const auto& outputs = m_platform->outputs();
    auto outIt = std::ranges::find(outputs, inst.outputName, &WaylandOutput::name);
    if (outIt == outputs.end()) {
      return true;
    }
    auto resolved = pollen::desktop::config::resolveForOutput(*it->second.first, m_config->config().shell, *outIt);
    if (!resolved.enabled) {
      return true;
    }
    return !barConfigSurfaceFieldsEqual(inst.barConfig, resolved);
  };
  std::unordered_set<std::uint32_t> outputsNeedingRecreate;
  for (const auto& instUp : m_instances) {
    if (needsSurfaceRecreate(*instUp)) {
      outputsNeedingRecreate.insert(instUp->outputName);
    }
  }

  // For each existing instance, decide whether to rebuild contents in place
  // (surface preserved → no exclusive-zone churn) or destroy (will be recreated
  // by syncInstances below). Any bar on an output flagged above is destroyed so the
  // whole output is rebuilt in config order.
  bool destroyedAny = false;
  std::erase_if(m_instances, [&](const std::unique_ptr<BarInstance>& instUp) {
    auto& inst = *instUp;
    auto it = newBarsByName.find(inst.barConfig.name);
    auto destroy = [&] {
      m_surfaceMap.erase(inst.surface->wlSurface());
      if (m_hoveredInstance == &inst) {
        m_hoveredInstance = nullptr;
      }
      destroyedAny = true;
      return true;
    };
    if (outputsNeedingRecreate.contains(inst.outputName)) {
      return destroy();
    }
    if (it == newBarsByName.end()) {
      return destroy();
    }

    const auto& outputs = m_platform->outputs();
    auto outIt = std::ranges::find(outputs, inst.outputName, &WaylandOutput::name);
    if (outIt == outputs.end()) {
      return destroy();
    }

    auto resolved = pollen::desktop::config::resolveForOutput(*it->second.first, m_config->config().shell, *outIt);
    if (!resolved.enabled) {
      return destroy();
    }

    inst.barIndex = it->second.second;
    inst.rebuildContents(resolved);
    return false;
  });

  // Drain pending Wayland events for the just-destroyed surfaces before
  // creating new ones. Without this, the roundtrip inside LayerSurface::initialize
  // reads stale closures for dead proxies, which libwayland drops without freeing.
  if (destroyedAny && wl_display_roundtrip(m_platform->display()) < 0) {
    const int roundtripErrno = errno;
    kLog.error(
        "Wayland roundtrip failed after destroying stale bar surfaces: {}",
        m_platform->wayland().describeDisplayError(roundtripErrno)
    );
  }

  syncInstances();
}

void Bar::closeAllInstances() {
  m_surfaceMap.clear();
  m_hoveredInstance = nullptr;
  m_instances.clear();
}

void Bar::onOutputChange() { syncInstances(); }

void Bar::onWorkspaceChanged() {
  if (m_platform == nullptr) {
    return;
  }

  bool anyChanged = false;
  for (const auto& output : m_platform->outputs()) {
    const std::string activeId = activeWorkspaceId(m_platform->workspaces(output.output));
    if (activeId.empty()) {
      continue;
    }

    auto& last = m_lastActiveWorkspaceByOutput[output.name];
    if (!last.empty() && last != activeId) {
      m_pendingWorkspaceRevealOutputs.insert(output.name);
      anyChanged = true;
    }
    last = activeId;
  }

  if (anyChanged) {
    m_workspaceRevealDebounce.start(kWorkspaceRevealDebounce, [this] { applyPendingWorkspaceReveal(); });
  }
  scheduleSmartAutoHideReevaluation();
}

void Bar::scheduleSmartAutoHideReevaluation() {
  if (m_smartAutoHideReevalQueued) {
    return;
  }
  m_smartAutoHideReevalQueued = true;
  DeferredCall::callLater([this] {
    m_smartAutoHideReevalQueued = false;
    reevaluateSmartAutoHide();
  });
}

void Bar::reevaluateSmartAutoHide() {
  for (const auto& instance : m_instances) {
    instance->syncSmartAutoHide(isWorkspacePeekActive());
  }
}

bool Bar::isWorkspacePeekActive() const noexcept {
  return m_workspaceRevealDebounce.active() || m_workspacePeekHideTimer.active();
}

void Bar::applyPendingWorkspaceReveal() {
  if (m_platform == nullptr) {
    return;
  }

  const auto pendingOutputs = std::move(m_pendingWorkspaceRevealOutputs);
  m_pendingWorkspaceRevealOutputs.clear();

  std::vector<BarInstance*> peeked;
  peeked.reserve(m_instances.size());
  for (const std::uint32_t outputName : pendingOutputs) {
    for (const auto& instanceUp : m_instances) {
      auto* instance = instanceUp.get();
      if (instance->outputName != outputName
          || !instance->barConfig.enabled
          || !instance->barConfig.isAutoHideEnabled()
          || !instance->barConfig.showOnWorkspaceSwitch) {
        continue;
      }

      instance->reveal();
      if (instance->pointer.inside) {
        continue;
      }
      if (!instance->autoHideSuppressed()) {
        peeked.push_back(instance);
      }
    }
  }

  if (peeked.empty()) {
    return;
  }

  m_workspacePeekHideTimer.start(kWorkspacePeekHold, [this, peeked = std::move(peeked)] {
    for (BarInstance* instance : peeked) {
      // Instances may have been destroyed (output removal, reload) while the timer was pending.
      const bool alive = std::ranges::any_of(m_instances, [instance](const std::unique_ptr<BarInstance>& up) {
        return up.get() == instance;
      });
      if (alive && instance->pointerHideAllowed() && !instance->pointer.inside && !instance->autoHideSuppressed()) {
        instance->hide(true);
      }
    }
  });
}

void Bar::refresh() {
  for (auto& inst : m_instances) {
    inst->surface->requestUpdate();
    if (inst->animations.hasActive() || inst->needsFrameTick()) {
      inst->surface->requestRedraw();
    }
  }
}

void Bar::requestRedraw() {
  for (auto& inst : m_instances) {
    inst->surface->requestRedraw();
  }
}

void Bar::requestLayout() {
  for (auto& inst : m_instances) {
    inst->surface->requestLayout();
  }
}

void Bar::reevaluateAutoHide() {
  for (const auto& instance : m_instances) {
    instance->hideIfIdle();
  }
}

void Bar::rearmTooltipForHoveredWidget() {
  if (m_hoveredInstance != nullptr) {
    m_hoveredInstance->rearmTooltip();
  }
}

void Bar::reevaluateAutoHideAfterPopup() {
  for (const auto& instance : m_instances) {
    instance->resyncPointer();
    if (instance->pointer.inside) {
      m_hoveredInstance = instance.get();
    } else if (m_hoveredInstance == instance.get()) {
      m_hoveredInstance = nullptr;
    }
    instance->surface->requestRedraw();
  }
  reevaluateAutoHide();
}

bool Bar::isVisible() const noexcept {
  return std::ranges::any_of(m_instances, [](const auto& inst) { return inst->effectivelyVisible(); });
}

void Bar::setInstanceVisible(BarInstance& instance, bool visible) {
  instance.setIpcVisible(visible);
  if (!visible && m_hoveredInstance == &instance) {
    m_hoveredInstance = nullptr;
  }
}

std::optional<LayerPopupParentContext> Bar::popupParentContextForSurface(wl_surface* surface) const noexcept {
  const auto* instance = instanceForSurface(surface);
  return instance != nullptr ? instance->popupParentContext() : std::nullopt;
}

std::optional<LayerPopupParentContext> Bar::preferredPopupParentContext(wl_output* output) const noexcept {
  const BarInstance* instance = instanceForBar(output, {});
  if (instance == nullptr && !m_instances.empty()) {
    instance = m_instances.front().get();
  }
  return instance != nullptr ? instance->popupParentContext() : std::nullopt;
}

bool Bar::rightClickNearest(wl_output* output, float x, float y) {
  const auto* info = m_platform != nullptr ? m_platform->findOutputByWl(output) : nullptr;
  if (info == nullptr) {
    return false;
  }
  BarInstance* nearest = nullptr;
  float nearestDistance = std::numeric_limits<float>::max();
  std::pair<float, float> nearestOrigin;
  for (const auto& instance : m_instances) {
    if (instance->output != output || !instance->barConfig.enabled || !instance->acceptsPointerInput()) {
      continue;
    }
    const auto origin = instance->originOnOutput(*info);
    const auto& body = instance->body;
    const float left = origin.first + static_cast<float>(body.x);
    const float top = origin.second + static_cast<float>(body.y);
    const float dx = x - std::clamp(x, left, left + static_cast<float>(body.width));
    const float dy = y - std::clamp(y, top, top + static_cast<float>(body.height));
    if (const float distance = std::hypot(dx, dy); distance < nearestDistance) {
      nearest = instance.get();
      nearestDistance = distance;
      nearestOrigin = origin;
    }
  }
  if (nearest == nullptr) {
    return false;
  }
  nearest->deadZone.run(
      *nearest, pollen::desktop::bar::Gesture::Right, x - nearestOrigin.first, y - nearestOrigin.second,
      m_actionDispatcher
  );
  return true;
}

std::vector<InputRect> Bar::surfaceRectsForOutput(wl_output* output) const {
  std::vector<InputRect> rects;
  if (m_platform == nullptr || output == nullptr) {
    return rects;
  }

  const WaylandOutput* wlOutput = m_platform->findOutputByWl(output);
  if (wlOutput == nullptr) {
    return rects;
  }
  if (!wlOutput->hasUsableGeometry()) {
    return rects;
  }
  for (const auto& instance : m_instances) {
    if (instance->output != output || !instance->inputRegion) {
      continue;
    }
    const auto [x, y] = instance->originOnOutput(*wlOutput);
    for (auto rect : *instance->inputRegion) {
      rect.x += static_cast<int>(x);
      rect.y += static_cast<int>(y);
      rects.push_back(rect);
    }
  }
  return rects;
}

std::vector<wl_surface*> Bar::caffeineAnchorSurfaces() const {
  std::vector<wl_surface*> surfaces;
  surfaces.reserve(m_instances.size());
  for (const auto& instance : m_instances) {
    if (!instance->acceptsPointerInput() || !instance->contentVisuallyShown()) {
      continue;
    }
    if (wl_surface* s = instance->surface->wlSurface(); s != nullptr) {
      surfaces.push_back(s);
    }
  }
  return surfaces;
}

LayerSurface* Bar::panelHostSurface(wl_output* output, std::string_view barName) const noexcept {
  const BarInstance* instance = instanceForBar(output, barName);
  if (instance == nullptr || !instance->canHostPanel()) {
    return nullptr;
  }
  // Exclusive bars stack in creation order. Keep the opening widget's anchor and focus,
  // but join the panel to the surface it touches on the desktop side of the stack.
  if (instance->reservesExclusiveZone()) {
    for (const auto& other : m_instances) {
      if (other->output == output
          && other->barIndex > instance->barIndex
          && other->barConfig.position == instance->barConfig.position
          && !other->barConfig.fitContent
          && other->effectiveLayer() == instance->effectiveLayer()
          && other->materialReady()
          && other->reservesExclusiveZone()) {
        instance = other.get();
      }
    }
  }
  return instance->surface.get();
}

std::vector<panel_placement::BarSlot> Bar::panelBarSlots(wl_output* output) const {
  std::vector<panel_placement::BarSlot> slots;
  for (const auto& instance : m_instances) {
    const auto& config = instance->barConfig;
    if (instance->output != output || !config.enabled) {
      continue;
    }
    const bool vertical = config.position == "left" || config.position == "right";
    const int length = vertical ? instance->body.height : instance->body.width;
    // A full bar keeps its place before its first layout. One that fits its content has no size until then.
    const bool sized = !config.fitContent || length > 0;
    slots.push_back(
        {.config = &config,
         .length = length,
         .layer = instance->effectiveLayer(),
         .joinable = sized && panelHostSurface(output, config.name) != nullptr,
         .reserves =
             sized && barShouldReserveExclusiveZone(config, instance->released(), instance->contentVisuallyShown())}
    );
  }
  return slots;
}

LayerShellLayer Bar::highestLayerForOutput(wl_output* output) const noexcept {
  LayerShellLayer highest = LayerShellLayer::Top;
  for (const auto& instance : m_instances) {
    if (instance->output != output || !instance->barConfig.enabled) {
      continue;
    }
    // Hot corners are only rebuilt on reload, so they follow the resting layer, not a transient promotion.
    const LayerShellLayer layer = instance->restingLayer();
    if (static_cast<std::uint32_t>(layer) > static_cast<std::uint32_t>(highest)) {
      highest = layer;
    }
  }
  return highest;
}

void Bar::setAttachedPanelOpen(wl_output* output, std::string_view barName, bool open) {
  if (auto* instance = instanceForBar(output, barName); instance != nullptr) {
    instance->setAttachedPanelOpen(open);
  }
}

bool Bar::isAttachedPanelBarSettled(wl_output* output, std::string_view barName) const noexcept {
  const BarInstance* instance = instanceForBar(output, barName);
  return instance != nullptr && instance->materialReady();
}

void Bar::revealAutoHideForAttachedPanel(wl_output* output, std::string_view barName) {
  if (auto* instance = instanceForBar(output, barName); instance != nullptr) {
    instance->reveal();
  }
}

void Bar::beginAttachedPopup(wl_surface* surface) {
  if (auto* instance = instanceForSurface(surface); instance != nullptr) {
    instance->setAttachedPopupOpen(true);
  }
}

void Bar::endAttachedPopup(wl_surface* surface) {
  auto* instance = instanceForSurface(surface);
  if (instance == nullptr) {
    return;
  }
  instance->setAttachedPopupOpen(false);
  if (instance->attachedPopupCount == 0) {
    reevaluateAutoHideAfterPopup();
  }
}

void Bar::syncInstances() {
  const auto& outputs = m_platform->outputs();
  const auto& bars = m_config->config().bars;

  std::erase_if(m_lastActiveWorkspaceByOutput, [&outputs](const auto& pair) {
    return std::ranges::find(outputs, pair.first, &WaylandOutput::name) == outputs.end();
  });

  for (const auto& output : outputs) {
    if (!output.done || !output.hasUsableGeometry()) {
      continue;
    }
    auto& last = m_lastActiveWorkspaceByOutput[output.name];
    if (last.empty()) {
      last = activeWorkspaceId(m_platform->workspaces(output.output));
    }
  }

  // Layer-shell surfaces are output-bound, but some compositors do not reposition an existing surface after that
  // output moves. Recreate every bar on an affected output to preserve their config-order stacking.
  std::unordered_set<std::uint32_t> outputsNeedingRecreate;
  for (const auto& instance : m_instances) {
    const auto output = std::ranges::find(outputs, instance->outputName, &WaylandOutput::name);
    if (output != outputs.end() && output->done && output->hasUsableGeometry() && !instance->matchesGeometry(*output)) {
      outputsNeedingRecreate.insert(output->name);
    }
  }

  // Remove instances for outputs that no longer exist or whose output geometry changed.
  std::erase_if(m_instances, [&outputs, &outputsNeedingRecreate, this](const auto& inst) {
    const auto it = std::ranges::find(outputs, inst->outputName, &WaylandOutput::name);
    const bool found = it != outputs.end() && it->done && it->hasUsableGeometry();
    const bool recreate = found && outputsNeedingRecreate.contains(inst->outputName);
    if (!found || recreate) {
      kLog.info("removing instance for output {}", inst->outputName);
    }
    if (!found || recreate) {
      m_surfaceMap.erase(inst->surface->wlSurface());
      if (m_hoveredInstance == inst.get()) {
        m_hoveredInstance = nullptr;
      }
    }
    return !found || recreate;
  });

  // Create instances for each bar definition × each output
  for (std::size_t barIdx = 0; barIdx < bars.size(); ++barIdx) {
    for (const auto& output : outputs) {
      if (!output.done || !output.hasUsableGeometry()) {
        continue;
      }

      bool exists = std::ranges::any_of(m_instances, [&output, barIdx](const auto& inst) {
        return inst->outputName == output.name && inst->barIndex == barIdx;
      });
      if (!exists) {
        auto resolved = pollen::desktop::config::resolveForOutput(bars[barIdx], m_config->config().shell, output);
        if (!resolved.enabled) {
          continue;
        }
        createInstance(output, barIdx, resolved);
      }
    }
  }

  if (m_idleInhibitor != nullptr) {
    m_idleInhibitor->resyncAnchorSurfaces();
  }
  reevaluateSmartAutoHide();
}

void Bar::createInstance(const WaylandOutput& output, std::size_t barIndex, const BarConfig& barConfig) {
  auto instance = std::make_unique<BarInstance>(*m_context, output, barIndex, barConfig);
  if (!instance->createSurface(output)) {
    return;
  }
  m_surfaceMap[instance->surface->wlSurface()] = instance.get();
  m_instances.push_back(std::move(instance));
}

bool Bar::wantsSecondTicks() const {
  return std::ranges::any_of(m_instances, [](const auto& instance) { return instance->wantsSecondTicks(); });
}

bool Bar::onPointerEvent(const PointerEvent& event) {
  BarInstance* target = event.surface != nullptr ? instanceForSurface(event.surface) : m_hoveredInstance;

  if (target != nullptr) {
    if (!target->acceptsPointerInput()) {
      target->clearPointerState();
      if (m_hoveredInstance == target) {
        m_hoveredInstance = nullptr;
      }
      return false;
    }
    if (target->routeToWidgets(event)) {
      return true;
    }
  } else {
    for (const auto& instance : m_instances) {
      if (instance->acceptsPointerInput() && instance->routeToWidgets(event)) {
        return true;
      }
    }
  }

  if (target != nullptr && target->attachedPopupCount > 0) {
    switch (event.type) {
    case PointerEvent::Type::Enter:
      m_hoveredInstance = target;
      target->pointer.inside = true;
      break;
    case PointerEvent::Type::Leave:
      target->pointer.inside = false;
      if (m_hoveredInstance == target) {
        m_hoveredInstance = nullptr;
      }
      break;
    case PointerEvent::Type::Button:
      if (event.button == BTN_RIGHT && event.pressed) {
        const auto sx = static_cast<float>(event.sx);
        const auto sy = static_cast<float>(event.sy);
        if (!target->deadZone.handleButton(*target, sx, sy, event.button, m_actionDispatcher)) {
          target->openPanelAt(sx, sy, "control-center", "home", true);
        }
        return true;
      }
      break;
    case PointerEvent::Type::Motion:
    case PointerEvent::Type::Axis:
      break;
    }
    return false;
  }

  bool consumed = false;
  // Dispatching can re-enter the Wayland event loop (tooltip popup work), which may clear or change
  // m_hoveredInstance. Work on the instance the event was for, and compare before going on.
  BarInstance* hovered = m_hoveredInstance;
  switch (event.type) {
  case PointerEvent::Type::Enter:
    if (auto* entered = instanceForSurface(event.surface); entered != nullptr) {
      m_hoveredInstance = entered;
      entered->pointerEnter(event);
      if (m_hoveredInstance == entered) {
        entered->reveal();
      }
    }
    break;
  case PointerEvent::Type::Leave:
    if (hovered != nullptr) {
      hovered->pointerLeave();
      m_hoveredInstance = nullptr;
    }
    break;
  case PointerEvent::Type::Motion:
    if (hovered != nullptr) {
      hovered->pointerMotion(event);
      if (m_hoveredInstance == hovered) {
        hovered->hover.updateAccordions(hovered->inputDispatcher.hoveredArea());
      }
    }
    break;
  case PointerEvent::Type::Button:
    if (hovered != nullptr) {
      consumed = hovered->pointerButton(event);
    }
    break;
  case PointerEvent::Type::Axis:
    if (hovered != nullptr) {
      hovered->pointerAxis(event);
    }
    break;
  }

  // Trigger redraw if any widget changed visual state
  if (m_hoveredInstance != nullptr) {
    m_hoveredInstance->requestDirtyFrame();
  }

  return consumed;
}

BarInstance* Bar::instanceForSurface(wl_surface* surface) const noexcept {
  if (surface == nullptr) {
    return nullptr;
  }
  const auto it = m_surfaceMap.find(surface);
  return it != m_surfaceMap.end() ? it->second : nullptr;
}

BarInstance* Bar::instanceForBar(wl_output* output, std::string_view barName) const noexcept {
  if (output == nullptr) {
    return nullptr;
  }

  for (const auto& instance : m_instances) {
    if (instance->output != output) {
      continue;
    }
    if (barName.empty() || instance->barConfig.name == barName) {
      return instance.get();
    }
  }
  return nullptr;
}

std::expected<std::vector<BarInstance*>, std::string>
Bar::collectBarIpcInstances(std::span<const std::string_view> selectors) {
  if (m_config == nullptr) {
    return std::unexpected("config service not initialized");
  }

  std::vector<BarInstance*> instances;
  std::string_view barName = selectors.empty() ? std::string_view{} : selectors.front();
  std::string_view monitorSelector = selectors.size() < 2 ? std::string_view{} : selectors[1];
  if (!barName.empty()) {
    const bool knownBar = std::ranges::contains(m_config->config().bars, barName, &BarConfig::name);
    if (!knownBar) {
      if (monitorSelector.empty()) {
        monitorSelector = barName;
        barName = {};
      } else {
        std::vector<std::string> knownBars;
        knownBars.reserve(m_config->config().bars.size());
        for (const auto& bar : m_config->config().bars) {
          knownBars.push_back(bar.name);
        }
        const std::string suffix =
            knownBars.empty() ? std::string() : std::string("; known: ") + StringUtils::join(knownBars, ", ");
        return std::unexpected("unknown bar \"" + std::string(barName) + "\"" + suffix);
      }
    }
  }

  const auto matchesBar = [&](const BarInstance& instance) {
    return barName.empty() || instance.barConfig.name == barName;
  };

  if (monitorSelector.empty()) {
    for (const auto& instance : m_instances) {
      if (matchesBar(*instance)) {
        instances.push_back(instance.get());
      }
    }
    if (instances.empty()) {
      if (!barName.empty()) {
        return std::unexpected("no instances matched bar \"" + std::string(barName) + "\"");
      }
      return std::unexpected("no bar instances are active");
    }
    return instances;
  }

  if (m_platform == nullptr) {
    return std::unexpected("bar service not initialized");
  }

  const std::string selector(monitorSelector);
  std::vector<std::string> outputMatches;
  std::vector<std::string> knownOutputs;
  for (const auto& output : m_platform->outputs()) {
    if (output.connectorName.empty()) {
      continue;
    }
    knownOutputs.push_back(output.connectorName);
    if (outputMatchesSelector(selector, output)) {
      outputMatches.push_back(output.connectorName);
    }
  }

  std::ranges::sort(knownOutputs);
  knownOutputs.erase(std::ranges::unique(knownOutputs).begin(), knownOutputs.end());
  std::ranges::sort(outputMatches);
  outputMatches.erase(std::ranges::unique(outputMatches).begin(), outputMatches.end());

  if (outputMatches.empty()) {
    std::string error = "unknown monitor selector \"" + selector + "\"";
    if (!knownOutputs.empty()) {
      error += " (available: " + StringUtils::join(knownOutputs, ", ") + ")";
    }
    return std::unexpected(std::move(error));
  }
  if (outputMatches.size() > 1) {
    return std::unexpected(
        "monitor selector \"" + selector + "\" matched multiple outputs: " + StringUtils::join(outputMatches, ", ")
    );
  }

  for (const auto& instance : m_instances) {
    if (!matchesBar(*instance)) {
      continue;
    }
    const auto it = std::find_if(
        m_platform->outputs().begin(), m_platform->outputs().end(),
        [&instance](const WaylandOutput& output) { return output.output == instance->output; }
    );
    if (it != m_platform->outputs().end() && it->connectorName == outputMatches.front()) {
      instances.push_back(instance.get());
    }
  }

  if (instances.empty()) {
    std::string error = "no instances matched";
    if (!barName.empty()) {
      error += " bar \"" + std::string(barName) + "\"";
    }
    error += " on \"" + outputMatches.front() + "\"";
    return std::unexpected(std::move(error));
  }
  return instances;
}

DockWidget* Bar::findDockWidget(const IpcInvocationContext& context) const {
  const auto findIn = [&context](const std::vector<std::unique_ptr<Widget>>& widgets) -> DockWidget* {
    for (const auto& widget : widgets) {
      if (widget->configName() != context.widgetName) {
        continue;
      }
      if (auto* dock = dynamic_cast<DockWidget*>(widget.get()); dock != nullptr) {
        return dock;
      }
    }
    return nullptr;
  };

  for (const auto& instance : m_instances) {
    if (instance->barConfig.name != context.barName || instance->output != context.output) {
      continue;
    }
    for (const auto& lane : instance->lanes) {
      if (auto* dock = findIn(lane.widgets); dock != nullptr) {
        return dock;
      }
    }
  }
  return nullptr;
}

void Bar::registerIpc(IpcService& ipc) {
  // Widget gesture actions dispatch through the same registry.
  m_actionDispatcher.setIpcService(&ipc);

  ipc.bindCycle(pollen::desktop::cli::msg::dockCycle, [this, &ipc](const IpcService::Args& args) -> IpcService::Result {
    // Order comes from the dock's own model (pins, grouping, per-monitor filter), so the
    // target is a widget instance rather than a global window list.
    const auto& context = ipc.invocationContext();
    if (!context.has_value() || context->widgetName.empty()) {
      return std::unexpected("dock-cycle must be invoked from a dock widget gesture");
    }
    auto* dock = findDockWidget(*context);
    if (dock == nullptr) {
      return std::unexpected("no dock widget named '" + context->widgetName + "' on bar '" + context->barName + "'");
    }
    dock->cycleAdjacent(args.positionals.front() == "next" ? 1 : -1);
    return {};
  });

  const auto visibilityHandler = [this](std::optional<bool> requested) {
    return [this, requested](const IpcService::Args& args) -> IpcService::Result {
      auto targets = collectBarIpcInstances(args.positionals);
      if (!targets) {
        return std::unexpected(std::move(targets.error()));
      }
      const bool visible = requested
          ? *requested
          : std::ranges::none_of(*targets, [](const BarInstance* instance) { return instance->effectivelyVisible(); });
      for (BarInstance* instance : *targets) {
        setInstanceVisible(*instance, visible);
      }
      return {};
    };
  };
  ipc.bind(pollen::desktop::cli::msg::barShow, visibilityHandler(true));
  ipc.bind(pollen::desktop::cli::msg::barHide, visibilityHandler(false));
  ipc.bind(pollen::desktop::cli::msg::barToggle, visibilityHandler(std::nullopt));

  ipc.bind(pollen::desktop::cli::msg::barReserveToggle, [this](const IpcService::Args& args) -> IpcService::Result {
    auto targets = collectBarIpcInstances(args.positionals);
    if (!targets) {
      return std::unexpected(std::move(targets.error()));
    }
    for (BarInstance* instance : *targets) {
      instance->toggleReserveSpace();
    }
    return {};
  });

  ipc.bind(pollen::desktop::cli::msg::barAutoHideSet, [this](const IpcService::Args& args) -> IpcService::Result {
    auto targets = collectBarIpcInstances(std::span(args.positionals).subspan(1));
    if (!targets) {
      return std::unexpected(std::move(targets.error()));
    }
    const auto value = args.positionals.front();
    const bool enabled = value == "on" || value == "true" || value == "1";
    for (BarInstance* instance : *targets) {
      instance->setAutoHide(enabled, value == "smart");
    }
    return {};
  });

  ipc.bind(pollen::desktop::cli::msg::barLayerSet, [this](const IpcService::Args& args) -> IpcService::Result {
    auto targets = collectBarIpcInstances(std::span(args.positionals).subspan(1));
    if (!targets) {
      return std::unexpected(std::move(targets.error()));
    }
    const auto layer = args.positionals.front();
    for (BarInstance* instance : *targets) {
      instance->setLayerPolicy(layer);
      PanelManager::instance().onAttachedBarLayerChanged(instance->output, instance->barConfig.name, layer);
    }
    return {};
  });
}
