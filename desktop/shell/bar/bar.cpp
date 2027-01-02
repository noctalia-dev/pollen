#include "shell/bar/bar.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "config/widget_settings_registry.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "idle/idle_inhibitor.h"
#include "notification/notifications.h"
#include "scripting/plugin_registry.h"
#include "shell/bar/bar_reserved_zone.h"
#include "shell/bar/menu_placement.h"
#include "shell/bar/widget_reorder.h"
#include "shell/controls/reorder.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/style.h"
#include "wayland/layer_shell.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <limits>
#include <linux/input-event-codes.h>
#include <string>
#include <unordered_set>
#include <utility>
#include <wayland-client-core.h>

namespace {

  constexpr Logger kLog("bar");

  // Compare resolved fields, not the raw monitor overrides: material changes
  // must not tear down the output's stack of exclusive surfaces.
  bool barConfigSurfaceFieldsEqual(const BarConfig& a, const BarConfig& b) {
    return a.name == b.name
        && a.position == b.position
        && a.enabled == b.enabled
        && a.autoHide == b.autoHide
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

void Bar::initialize(
    const BarServices& services, IpcService& ipc, std::function<bool(const BarInstance&)> autoHideSuppressed,
    std::function<void(wl_output*)> barRaised
) {
  m_wayland = &services.wayland;
  m_config = &services.config;
  m_idleInhibitor = services.idleInhibitor;
  // Widget gesture actions dispatch through the same registry as IPC commands.
  m_actionDispatcher.setIpcService(&ipc);
  m_widgetFactory.emplace(services);
  m_context.emplace(
      BarContext{
          .platform = services.platform,
          .wayland = services.wayland,
          .config = services.config,
          .renderContext = *services.renderContext,
          .widgetFactory = *m_widgetFactory,
          .actions = m_actionDispatcher,
          .autoHideSuppressed = std::move(autoHideSuppressed),
          .attachedPopupChanged =
              [this](wl_surface* surface, bool open) {
                if (open) {
                  beginAttachedPopup(surface);
                } else {
                  endAttachedPopup(surface);
                }
              },
          .barRaised = std::move(barRaised),
      }
  );

  m_workspacePeek.emplace(services.platform, services.wayland, m_instances);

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
        if (m_config->barPreview().bars != m_lastBars
            || m_config->barPreview().widgets != m_lastWidgets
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
  closeEditMenu();
  kLog.info("reloading config");
  const auto& preview = m_config->barPreview();
  const bool recreateForOrder = barSurfaceOrderRequiresRecreate(m_lastBars, preview.bars);
  m_lastBars = preview.bars;
  m_lastWidgets = preview.widgets;
  m_lastPlugins = m_config->config().plugins;
  m_lastOutlineWidth = m_config->config().shell.material.outlineWidth;
  m_lastScreenFrame = m_config->config().shell.screenFrame;
  // Plugin sources and the enabled set may have changed since the last scan.
  scripting::PluginRegistry::instance().ensureScanned();

  if (recreateForOrder) {
    kLog.info("bar order changed; recreating layer-shell surfaces");
    closeAllInstances();
    if (wl_display_roundtrip(m_wayland->display()) < 0) {
      const int roundtripErrno = errno;
      kLog.error(
          "Wayland roundtrip failed after destroying bar surfaces for order change: {}",
          m_wayland->describeDisplayError(roundtripErrno)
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
    const auto& outputs = m_wayland->outputs();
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

    const auto& outputs = m_wayland->outputs();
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
  if (destroyedAny && wl_display_roundtrip(m_wayland->display()) < 0) {
    const int roundtripErrno = errno;
    kLog.error(
        "Wayland roundtrip failed after destroying stale bar surfaces: {}",
        m_wayland->describeDisplayError(roundtripErrno)
    );
  }

  syncInstances();
}

void Bar::closeAllInstances() {
  closeEditMenu();
  m_surfaceMap.clear();
  m_hoveredInstance = nullptr;
  m_instances.clear();
}

void Bar::onOutputChange() {
  closeEditMenu();
  if (m_hoveredInstance && m_hoveredInstance->reorder) {
    m_hoveredInstance->reorder->cancel();
    m_hoveredInstance->requestDirtyFrame();
  }
  syncInstances();
}

void Bar::onWorkspaceChanged() {
  if (!m_workspacePeek) {
    return;
  }
  m_workspacePeek->onWorkspaceChanged();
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
    instance->syncSmartAutoHide(m_workspacePeek->active());
  }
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

void Bar::setDesktopEditing(BarEditMode mode) {
  const bool editing = mode != BarEditMode::Off;
  if (!m_context || (!editing && !m_context->desktopEditing())) {
    return;
  }
  closeEditMenu();
  m_context->editMode = mode;
  if (editing) {
    m_hoveredInstance = nullptr;
  }
  for (auto& instance : m_instances) {
    instance->syncDesktopEditing();
  }
}

void Bar::setInstanceVisible(BarInstance& instance, bool visible) {
  if (!visible) {
    closeEditMenu();
  }
  instance.setIpcVisible(visible);
  if (!visible && m_hoveredInstance == &instance) {
    m_hoveredInstance = nullptr;
  }
  if (m_idleInhibitor != nullptr) {
    m_idleInhibitor->resyncAnchorSurfaces();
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
  const auto* info = m_wayland != nullptr ? m_wayland->outputs().find(output) : nullptr;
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
  nearest->emptySpace.run(
      *nearest, pollen::desktop::bar::Gesture::Right, x - nearestOrigin.first, y - nearestOrigin.second,
      m_actionDispatcher
  );
  return true;
}

std::vector<InputRect> Bar::surfaceRectsForOutput(wl_output* output) const {
  std::vector<InputRect> rects;
  if (m_wayland == nullptr || output == nullptr) {
    return rects;
  }

  const WaylandOutput* wlOutput = m_wayland->outputs().find(output);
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
    if (instance->released() || !instance->contentVisuallyShown()) {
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

void Bar::followAttachedPanel(wl_output* output, std::string_view barName, float progress, bool opening) {
  if (auto* instance = instanceForBar(output, barName); instance != nullptr) {
    instance->followPanel(progress, opening);
  }
}

std::optional<BarSlide> Bar::attachedPanelSlide(wl_output* output, std::string_view barName) const noexcept {
  const BarInstance* instance = instanceForBar(output, barName);
  return instance != nullptr ? instance->panelSlide() : std::nullopt;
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
  const auto& outputs = m_wayland->outputs();
  const auto& bars = m_config->barPreview().bars;

  m_workspacePeek->onOutputChange();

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

void Bar::reportEditResult(bool staged) {
  if (staged) {
    reload();
  } else {
    notify::error("Pollen Desktop", i18n::tr("bar-editor.save-failed"), m_config->lastMutationError());
  }
}

void Bar::closeEditMenu() {
  if (m_editMenu) {
    m_editMenu->close();
  }
}

bool Bar::onEditMenuPointerEvent(const PointerEvent& event) {
  if (!m_editMenu || !m_editMenu->isOpen()) {
    return false;
  }
  if (m_editMenu->onPointerEvent(event)) {
    return true;
  }
  if (event.type == PointerEvent::Type::Button && event.pressed) {
    closeEditMenu();
    return true;
  }
  return false;
}

void Bar::openEditMenu(BarInstance& instance, const PointerEvent& event) {
  using namespace pollen::desktop::bar;
  const auto target = instance.reorderGeometry.editTarget(static_cast<float>(event.sx), static_cast<float>(event.sy));
  const auto parent = instance.popupParentContext();
  if (!target || !parent) {
    return;
  }
  auto types = settings::widgetTypes();
  std::ranges::sort(types, {}, &settings::WidgetTypeInfo::label);
  std::vector<ContextMenuControlEntry> rows;
  rows.reserve(types.size() + 3);
  if (target->item) {
    const bool group = isGroupToken(widgetEntry(instance.barConfig, *target->item));
    rows.push_back(
        {.label = group ? i18n::tr("bar-editor.remove-group") : i18n::tr("bar-editor.remove"),
         .glyph = "trash",
         .destructive = true}
    );
    rows.push_back({.enabled = false, .separator = true});
  }
  rows.push_back({.label = i18n::tr("bar-editor.add"), .enabled = false, .header = true});
  auto choices = std::make_shared<std::vector<std::string>>();
  choices->reserve(types.size());
  for (auto& type : types) {
    choices->push_back(std::move(type.type));
    rows.push_back(
        {.id = static_cast<std::int32_t>(choices->size()),
         .label = std::move(type.label),
         .glyph = std::move(type.icon)}
    );
  }

  if (!m_editMenu) {
    m_editMenu = std::make_unique<ContextMenuPopup>(*m_wayland, m_context->renderContext);
    m_editMenu->setOnDismissed([this] { m_editMenu->setOnActivate({}); });
  }
  m_editMenu->setOnActivate([this, surface = parent->surface, edit = *target,
                             choices = std::move(choices)](const ContextMenuControlEntry& row) {
    auto* bar = instanceForSurface(surface);
    if (m_context->editMode != BarEditMode::Bars || !bar || !bar->reorder || bar->released()) {
      return;
    }
    if (row.id == 0) {
      reportEditResult(removeWidget(*m_config, bar->barConfig, *edit.item));
    } else if (row.id > 0) {
      const auto index = static_cast<std::size_t>(row.id - 1);
      reportEditResult(addWidget(*m_config, bar->barConfig, edit.insertion, std::move(choices->at(index))));
    }
  });
  const auto& body = instance.body;
  const bool vertical = instance.barConfig.position == "left" || instance.barConfig.position == "right";
  const auto noHighlight = rows.size();
  m_editMenu->open({
      .entries = std::move(rows),
      .minMenuWidth = 240.F,
      .maxMenuWidth = Style::menuAutoMaxWidth,
      .maxVisible = 12,
      .initialHighlight = noHighlight,
      .anchor = vertical ? PopupAnchorRect{body.x, static_cast<int>(event.sy), body.width, 1}
                         : PopupAnchorRect{static_cast<int>(event.sx), body.y, 1, body.height},
      .parent =
          {.attach = parent->attach,
           .output = parent->output,
           .keyboardGrab = m_wayland->extension<LayerShell>().popupKeyboardGrab(parent->surface)},
      .pointerParentSurface = parent->surface,
      .inputSerial = event.serial,
      .placement = barMenuPlacement(instance.surface->anchor()),
  });
}

bool Bar::onPointerEvent(const PointerEvent& event) {
  BarInstance* target = event.surface != nullptr ? instanceForSurface(event.surface) : m_hoveredInstance;
  if (m_context && m_context->desktopEditing()) {
    if (!target) {
      return false;
    }
    if (event.type == PointerEvent::Type::Enter) {
      m_hoveredInstance = target;
    } else if (event.type == PointerEvent::Type::Leave && m_hoveredInstance == target) {
      m_hoveredInstance = nullptr;
    }
    if (target->reorder && !target->released()) {
      if (event.type == PointerEvent::Type::Button
          && event.button == BTN_RIGHT
          && event.pressed
          && !target->reorder->active()) {
        openEditMenu(*target, event);
        return true;
      }
      const auto move = target->reorder->onPointerEvent(event);
      target->requestDirtyFrame();
      // Previewing rebuilds the input scene. Dispatch must finish first.
      if (move) {
        reportEditResult(pollen::desktop::bar::moveWidget(*m_config, target->barConfig, *move));
      }
    }
    return true;
  }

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
        if (!target->emptySpace.handleButton(*target, sx, sy, event.button, m_actionDispatcher)) {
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
        hovered->hover.update(hovered->inputDispatcher.hoveredArea());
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
