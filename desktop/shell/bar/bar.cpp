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
#include "shell/bar/bar_reserved_zone.h"
#include "shell/bar/bar_surface_geometry.h"
#include "shell/bar/section_layout.h"
#include "shell/bar/widget.h"
#include "shell/bar/widget_gesture_defaults.h"
#include "shell/bar/widgets/dock/widget.h"
#include "shell/bar/widgets/plugin_widget.h"
#include "shell/bar/widgets/tray_widget.h"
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
  constexpr std::int32_t kAutoHideTriggerPx = 3;
  constexpr float kAutoHideSlideExtraPx = 4.0F;

  std::string activeWorkspaceId(const std::vector<Workspace>& workspaces) {
    for (const auto& workspace : workspaces) {
      if (workspace.active) {
        if (!workspace.id.empty()) {
          return workspace.id;
        }
        if (!workspace.name.empty()) {
          return workspace.name;
        }
        if (workspace.index.has_value()) {
          return std::to_string(*workspace.index);
        }
        return {};
      }
    }
    return {};
  }

  bool barSupportsSlideBehavior(const BarConfig& cfg) noexcept { return cfg.isAutoHideEnabled(); }

  bool barPointerHideAllowed(const BarInstance& instance) noexcept {
    if (instance.barConfig.smartAutoHide) {
      return !instance.smartAutoHidePinnedVisible;
    }
    return instance.barConfig.autoHide;
  }

  bool pointInsideNode(const Node* node, float sceneX, float sceneY) {
    if (node == nullptr) {
      return false;
    }
    float localX = 0.0F;
    float localY = 0.0F;
    if (!Node::mapFromScene(node, sceneX, sceneY, localX, localY)) {
      return false;
    }
    return localX >= 0.0F && localX < node->width() && localY >= 0.0F && localY < node->height();
  }

  Widget* widgetAtPoint(const std::vector<std::unique_ptr<Widget>>& widgets, float sceneX, float sceneY) {
    for (const auto& widgetPtr : std::views::reverse(widgets)) {
      auto* widget = widgetPtr.get();
      if (widget == nullptr
          || widget->isBarClickThrough()
          || widget->barPointerSuppressed()
          || widget->outerNode() == nullptr
          || !widget->outerNode()->visible()) {
        continue;
      }
      // Bounds only, never Node::hitTest: hit outsets deliberately extend a widget's clickable
      // band past its ink (bar.cpp applies the hover pill padding that way), and treating that
      // band as "on a widget" would carve unreachable holes out of the dead zone.
      if (pointInsideNode(widget->outerNode(), sceneX, sceneY)) {
        return widget;
      }
    }
    for (const auto& widgetPtr : std::views::reverse(widgets)) {
      auto* widget = widgetPtr.get();
      if (widget == nullptr || widget->isBarClickThrough() || widget->barPointerSuppressed()) {
        continue;
      }
      auto* root = widget != nullptr ? widget->outerNode() : nullptr;
      auto* bounds = widget != nullptr ? widget->layoutBoundsNode() : nullptr;
      if (root == nullptr || bounds == nullptr || bounds == root || root->parent() != bounds || !bounds->visible()) {
        continue;
      }
      if (pointInsideNode(bounds, sceneX, sceneY)) {
        return widget;
      }
    }
    return nullptr;
  }

  Widget* widgetAtPoint(const BarInstance& instance, float sceneX, float sceneY) {
    // Lifted items can sit outside their resting widget. Respect the slot and viewport clips.
    if (instance.inwardOutset > 0 && !pointInsideNode(instance.contentClip, sceneX, sceneY)) {
      for (const Node* hit = Node::hitTest(instance.sceneRoot.get(), sceneX, sceneY); hit; hit = hit->parent()) {
        if (const auto it = instance.widgetByRoot.find(hit); it != instance.widgetByRoot.end()) {
          return it->second;
        }
      }
    }
    if (auto* widget = widgetAtPoint(instance.endWidgets, sceneX, sceneY); widget != nullptr) {
      return widget;
    }
    if (auto* widget = widgetAtPoint(instance.centerWidgets, sceneX, sceneY); widget != nullptr) {
      return widget;
    }
    return widgetAtPoint(instance.startWidgets, sceneX, sceneY);
  }

  std::pair<float, float> surfaceOriginForOutputLocal(const BarInstance& instance, const WaylandOutput& outputInfo) {
    if (instance.surface == nullptr) {
      return {0.0F, 0.0F};
    }
    const auto* surface = instance.surface.get();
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

  bool isBarDeadZone(const BarInstance& instance, float sceneX, float sceneY) {
    if (widgetAtPoint(instance, sceneX, sceneY) != nullptr) {
      return false;
    }
    return pointInsideNode(instance.startSection, sceneX, sceneY)
        || pointInsideNode(instance.centerSection, sceneX, sceneY)
        || pointInsideNode(instance.endSection, sceneX, sceneY)
        || pointInsideNode(instance.sceneRoot.get(), sceneX, sceneY);
  }

  // Bar tooltips stay suppressed while any panel opened from the bar is alive.
  void suppressTooltipForOpenPanel(std::string_view panelId) {
    TooltipManager::instance().suppressBarTooltipsForPanel(panelId);
  }

  // The dead zone has no widget to anchor to, so a panel action anchors at the pointer instead.
  void openPanelAtBarPointer(
      BarInstance& instance, float sx, float sy, CompositorPlatform* platform, std::string_view panelId,
      std::string_view context, bool toggle
  ) {
    auto& panelManager = PanelManager::instance();
    float anchorX = sx;
    float anchorY = sy;
    if (platform != nullptr && instance.output != nullptr) {
      if (const auto* out = platform->findOutputByWl(instance.output); out != nullptr && out->hasUsableGeometry()) {
        const auto [surfaceX, surfaceY] = surfaceOriginForOutputLocal(instance, *out);
        anchorX += surfaceX;
        anchorY += surfaceY;
      }
    }
    const PanelOpenRequest request{
        .output = instance.output,
        .anchorX = anchorX,
        .anchorY = anchorY,
        .hasAnchorPosition = true,
        .context = context,
        .sourceBarName = instance.barConfig.name,
    };
    if (toggle) {
      panelManager.togglePanel(std::string(panelId), request);
    } else if (panelId == "control-center") {
      panelManager.showPanel("control-center", request);
    } else {
      panelManager.openPanel(std::string(panelId), request);
    }
  }

  bool dispatchBarDeadZoneGesture(
      BarInstance& instance, pollen::desktop::bar::Gesture gesture, float sx, float sy, CompositorPlatform* platform,
      const pollen::desktop::bar::WidgetActionDispatcher& dispatcher
  ) {
    const auto* action = instance.deadZoneBindings.find(gesture);
    if (action == nullptr) {
      return false;
    }

    if (action->kind == pollen::desktop::bar::WidgetAction::Kind::Ipc
        && pollen::desktop::bar::isAnchoredPanelVerb(action->verb)) {
      const auto args = pollen::desktop::bar::parsePanelVerbArgs(action->args);
      if (args.panelId.empty()) {
        kLog.error(
            "bar.{}.dead_zone.actions.{}: \"{}\" needs a panel id", instance.barConfig.name, gestureConfigKey(gesture),
            action->verb
        );
        return false;
      }
      openPanelAtBarPointer(
          instance, sx, sy, platform, args.panelId, args.panelContext, action->verb == "panel-toggle"
      );
      return true;
    }

    // The dispatcher reports the command and the failure itself; repeating it here would double
    // every line on a held scroll.
    return dispatcher.run(*action, IpcInvocationContext{.barName = instance.barConfig.name, .output = instance.output});
  }

  bool handleBarDeadZoneButton(
      BarInstance& instance, float sx, float sy, std::uint32_t button, CompositorPlatform* platform,
      const pollen::desktop::bar::WidgetActionDispatcher& dispatcher
  ) {
    if (!isBarDeadZone(instance, sx, sy)) {
      return false;
    }
    const auto gesture = pollen::desktop::bar::gestureForButton(button);
    if (!gesture.has_value()) {
      return false;
    }
    return dispatchBarDeadZoneGesture(instance, *gesture, sx, sy, platform, dispatcher);
  }

  bool handleBarDeadZoneAxis(
      BarInstance& instance, float sx, float sy, const PointerEvent& event, CompositorPlatform* platform,
      const pollen::desktop::bar::WidgetActionDispatcher& dispatcher
  ) {
    if (!isBarDeadZone(instance, sx, sy)) {
      return false;
    }

    // Routed through a scene-less InputArea for detent accumulation. Cycle actions fire once per
    // gesture; other actions fire for every step, matching a widget's `scroll_repeat = "auto"`.
    instance.deadZoneAxisSink.setOnAxisHandler([&](const InputArea::PointerData& data) {
      const auto gesture = pollen::desktop::bar::gestureForScroll(data.axis, data.scrollSteps());
      if (!gesture.has_value()) {
        return false;
      }
      const auto* action = instance.deadZoneBindings.find(*gesture);
      if (!data.scrollStepStartsGesture() && action != nullptr && dispatcher.cycles(*action)) {
        return true;
      }
      return dispatchBarDeadZoneGesture(instance, *gesture, sx, sy, platform, dispatcher);
    });
    return instance.deadZoneAxisSink.dispatchAxis(
        sx, sy, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines,
        event.axisGestureSerial
    );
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

  // Auto rests on Top and is promoted to Overlay while an attached panel needs it.
  [[nodiscard]] LayerShellLayer restingBarLayer(const BarConfig& config) {
    return config.layer == "auto" ? LayerShellLayer::Top : layerShellLayerFromConfig(config.layer);
  }

  [[nodiscard]] LayerShellLayer effectiveBarLayer(const BarInstance& instance) {
    if (instance.barConfig.layer == "auto" && (instance.attachedPanelOpen || instance.autoLayerDemotionPending)) {
      return LayerShellLayer::Overlay;
    }
    return restingBarLayer(instance.barConfig);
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

  InputRect intersectInput(InputRect a, InputRect b) {
    const int x = std::max(a.x, b.x);
    const int y = std::max(a.y, b.y);
    return {x, y, std::min(a.x + a.width, b.x + b.width) - x, std::min(a.y + a.height, b.y + b.height) - y};
  }

  InputRect sceneBounds(const Node& node) {
    float x, y;
    Node::absolutePosition(&node, x, y);
    return InputRect::fromLayout({.x = x, .y = y, .width = node.width(), .height = node.height()});
  }

  // The only path across the edge gap is along the actual bar, never its transparent inward pad.
  void barInputRegion(const BarInstance& instance, std::vector<InputRect>& rects) {
    const InputRect surface{
        0, 0, static_cast<int>(instance.surface->width()), static_cast<int>(instance.surface->height())
    };
    const auto& cfg = instance.barConfig;
    const bool vertical = cfg.position == "left" || cfg.position == "right";
    const bool autoHide = cfg.isAutoHideEnabled();
    const bool triggerOnly = autoHide
        && !instance.pointerInside
        && instance.attachedPopupCount == 0
        && instance.hideOpacity <= 0.5F
        && !instance.smartAutoHidePinnedVisible;
    const auto body = intersectInput(instance.body, surface);
    if (body.width <= 0 || body.height <= 0) {
      return;
    }

    if (autoHide) {
      const int strip = std::min(
          vertical ? surface.width : surface.height, triggerOnly ? kAutoHideTriggerPx : barAutoHideEdgeGutter(cfg)
      );
      if (strip > 0) {
        if (vertical) {
          rects.push_back({cfg.position == "right" ? surface.width - strip : 0, body.y, strip, body.height});
        } else {
          rects.push_back({body.x, cfg.position == "bottom" ? surface.height - strip : 0, body.width, strip});
        }
      }
      if (triggerOnly) {
        return;
      }
    }

    const bool overflow = instance.inwardOutset > 0 && instance.attachedPopupCount == 0;
    if (!cfg.deadZone.clickThrough) {
      rects.push_back(body);
      if (!overflow) {
        return;
      }
    }
    auto appendLane = [&](const auto& widgets, const Node* slot) {
      if (widgets.empty() || !slot) {
        return;
      }
      const auto exposed = intersectInput(sceneBounds(*slot), surface);
      if ((vertical ? exposed.height : exposed.width) <= 0) {
        return;
      }
      // Keep the route from the trigger to the resting widget available throughout a slide.
      const InputRect lane = vertical ? InputRect{body.x, exposed.y, body.width, exposed.height}
                                      : InputRect{exposed.x, body.y, exposed.width, body.height};
      for (const auto& widget : widgets) {
        const Node* node = widget->outerNode();
        if (!node
            || !node->visible()
            || !node->participatesInLayout()
            || !node->hitTestVisible()
            || widget->isBarClickThrough()
            || node->width() <= 0.0F
            || node->height() <= 0.0F) {
          continue;
        }
        if (cfg.deadZone.clickThrough) {
          auto rect = sceneBounds(*node);
          const int pad = static_cast<int>(std::ceil(cfg.widgetCapsulePadding));
          if (vertical) {
            rect = {body.x, rect.y - pad, body.width, rect.height + 2 * pad};
          } else {
            rect = {rect.x - pad, body.y, rect.width + 2 * pad, body.height};
          }
          rect = intersectInput(rect, lane);
          if (rect.width > 0 && rect.height > 0) {
            rects.push_back(rect);
          }
        }
        if (!overflow || !widget->barOverflowAllowed()) {
          continue;
        }
        const auto first = rects.size();
        widget->appendOverflowInput(rects);
        auto write = first;
        for (auto i = first; i < rects.size(); ++i) {
          const auto visible = intersectInput(rects[i], slot->clipChildren() ? exposed : surface);
          if (visible.width > 0 && visible.height > 0) {
            rects[write++] = visible;
          }
        }
        rects.resize(write);
      }
    };
    appendLane(instance.startWidgets, instance.startSlot);
    appendLane(instance.centerWidgets, instance.centerSlot);
    appendLane(instance.endWidgets, instance.endSlot);
  }

  void tickWidgets(std::vector<std::unique_ptr<Widget>>& widgets, float deltaMs) {
    for (auto& widget : widgets) {
      if (widget != nullptr && widget->needsFrameTick()) {
        widget->onFrameTick(deltaMs);
      }
    }
  }

  bool widgetsNeedFrameTick(const std::vector<std::unique_ptr<Widget>>& widgets) {
    return std::ranges::any_of(widgets, [](const auto& widget) {
      return widget != nullptr && widget->needsFrameTick();
    });
  }

  // Walks up from the hovered area to the bar widget that owns it, if any.
  Widget* widgetFromHoveredArea(BarInstance& instance, InputArea* hoveredArea) {
    for (const Node* node = hoveredArea; node != nullptr; node = node->parent()) {
      if (auto it = instance.widgetByRoot.find(node); it != instance.widgetByRoot.end()) {
        return it->second;
      }
    }
    return nullptr;
  }

  // An accordion run wants to be expanded while one of its widgets is hovered or, once it has started
  // unfolding, while the pointer stays anywhere over its capsule (gaps and padding included).
  bool accordionRunWantsExpansion(const BarInstance& instance, const BarCapsuleRun& run, const Widget* target) {
    if (target != nullptr && std::ranges::contains(run.widgets, target)) {
      return true;
    }
    return (run.accordionExpanded || run.accordionProgress > 0.0F)
        && instance.pointerInside
        && pointInsideNode(run.shell, instance.lastPointerSx, instance.lastPointerSy);
  }

  // The area the tooltip manager may show a tooltip for: none when the owning widget disables tooltips.
  InputArea* tooltipAreaForHover(BarInstance& instance, InputArea* hoveredArea) {
    const Widget* owner = widgetFromHoveredArea(instance, hoveredArea);
    return owner != nullptr && !owner->showsTooltip() ? nullptr : hoveredArea;
  }

  bool widgetsWantSecondTicks(const std::vector<std::unique_ptr<Widget>>& widgets) {
    return std::ranges::any_of(widgets, [](const auto& widget) {
      return widget != nullptr && widget->wantsSecondTicks();
    });
  }

} // namespace

BarInstance::~BarInstance() {
  // The dispatcher dies before the scene, so it cannot report the hovered area's destruction.
  if (surface) {
    TooltipManager::instance().forceDestroyForParent(surface->layerSurface());
  }
}

Bar::Bar() = default;

// Remove surface mappings before widget destructors can dismiss their popups.
Bar::~Bar() { closeAllInstances(); }

bool Bar::initialize(const BarServices& services) {
  m_platform = &services.platform;
  m_config = &services.config;
  m_notifications = services.notifications;
  m_tray = services.tray;
  m_audio = services.audio;
  m_easyEffects = services.easyEffects;
  m_upower = services.upower;
  m_sysmon = services.sysmon;
  m_powerProfiles = services.powerProfiles;
  m_network = services.network;
  m_modem = services.modem;
  m_externalIp = services.externalIp;
  m_idleInhibitor = services.idleInhibitor;
  m_mpris = services.mpris;
  m_audioSpectrum = services.audioSpectrum;
  m_httpClient = services.httpClient;
  m_weatherService = services.weather;
  m_renderContext = services.renderContext;
  m_nightLight = services.nightLight;
  m_themeService = services.theme;
  m_bluetooth = services.bluetooth;
  m_brightness = services.brightness;
  m_lockKeys = services.lockKeys;
  m_clipboard = services.clipboard;
  m_fileWatcher = services.fileWatcher;
  m_screenshots = services.screenshots;
  m_scriptApi = services.scriptApi;

  m_widgetFactory = std::make_unique<WidgetFactory>(services);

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
            applyBarMaterial(*instance);
          }
        }
      },
      "bar"
  );

  return true;
}

BarServices Bar::services() const {
  return {
      .platform = *m_platform,
      .config = *m_config,
      .notifications = m_notifications,
      .tray = m_tray,
      .audio = m_audio,
      .easyEffects = m_easyEffects,
      .upower = m_upower,
      .sysmon = m_sysmon,
      .powerProfiles = m_powerProfiles,
      .network = m_network,
      .modem = m_modem,
      .externalIp = m_externalIp,
      .idleInhibitor = m_idleInhibitor,
      .mpris = m_mpris,
      .audioSpectrum = m_audioSpectrum,
      .httpClient = m_httpClient,
      .weather = m_weatherService,
      .renderContext = m_renderContext,
      .nightLight = m_nightLight,
      .theme = m_themeService,
      .bluetooth = m_bluetooth,
      .brightness = m_brightness,
      .lockKeys = m_lockKeys,
      .clipboard = m_clipboard,
      .fileWatcher = m_fileWatcher,
      .screenshots = m_screenshots,
      .scriptApi = m_scriptApi,
  };
}

void Bar::onSecondTick() {
  // Without a widget that renders seconds, a full bar update once a minute is
  // enough, so skip the other 59 ticks instead of re-laying out every surface.
  const auto minute = std::chrono::floor<std::chrono::minutes>(std::chrono::system_clock::now());
  const bool minuteChanged = minute != m_lastTickMinute;
  m_lastTickMinute = minute;
  for (auto& inst : m_instances) {
    if (inst->surface == nullptr) {
      continue;
    }
    if (!minuteChanged && !instanceWantsSecondTicks(*inst)) {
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
  m_widgetFactory = std::make_unique<WidgetFactory>(services());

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
      if (inst.surface != nullptr) {
        m_surfaceMap.erase(inst.surface->wlSurface());
      }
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
    rebuildInstanceContents(inst, resolved);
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
  if (m_platform == nullptr || m_overlayDisplaySuppressed) {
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
  if (m_platform == nullptr || m_overlayDisplaySuppressed) {
    return;
  }

  for (const auto& instanceUp : m_instances) {
    BarInstance* instance = instanceUp.get();
    if (instance == nullptr
        || !instance->barConfig.enabled
        || !instance->barConfig.smartAutoHide
        || instance->surface == nullptr) {
      continue;
    }

    const bool wantsPinned = shell::smart_auto_hide::smartWantsPinnedVisible(*m_platform, instance->output);
    const bool pinnedChanged = wantsPinned != instance->smartAutoHidePinnedVisible;
    instance->smartAutoHidePinnedVisible = wantsPinned;

    const bool suppressAutoHide =
        (m_autoHideSuppressionCallback != nullptr) ? m_autoHideSuppressionCallback(*instance) : false;

    bool needsRedraw = pinnedChanged;
    if (wantsPinned) {
      if (instance->hideOpacity < 1.0F || pinnedChanged) {
        revealAutoHideBar(*instance);
        syncBarAutoHideInputRegion(*instance);
        syncBarSurfaceChrome(*instance);
        needsRedraw = true;
      }
    } else if (
        !instance->pointerInside
        && instance->attachedPopupCount == 0
        && !suppressAutoHide
        && (instance->hideOpacity > 0.0F || pinnedChanged)
        && (!instance->barConfig.showOnWorkspaceSwitch || !isWorkspacePeekActive())
    ) {
      startHideFadeOut(*instance);
      needsRedraw = true;
    }

    if (needsRedraw && instance->surface != nullptr) {
      instance->surface->requestRedraw();
    }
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
      if (instance == nullptr
          || instance->outputName != outputName
          || !instance->barConfig.enabled
          || !instance->barConfig.isAutoHideEnabled()
          || !instance->barConfig.showOnWorkspaceSwitch
          || instance->surface == nullptr) {
        continue;
      }

      revealAutoHideBar(*instance);
      if (instance->pointerInside) {
        continue;
      }
      const bool suppressAutoHide =
          (m_autoHideSuppressionCallback != nullptr) ? m_autoHideSuppressionCallback(*instance) : false;
      if (!suppressAutoHide) {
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
      if (!alive || !instance->barConfig.isAutoHideEnabled() || instance->pointerInside) {
        continue;
      }
      if (instance->barConfig.smartAutoHide && instance->smartAutoHidePinnedVisible) {
        continue;
      }
      const bool suppressAutoHide =
          (m_autoHideSuppressionCallback != nullptr) ? m_autoHideSuppressionCallback(*instance) : false;
      if (!suppressAutoHide) {
        startHideFadeOut(*instance, true);
      }
    }
  });
}

void Bar::refresh() {
  for (auto& inst : m_instances) {
    if (inst->surface != nullptr) {
      inst->surface->requestUpdate();
      if (inst->animations.hasActive() || instanceNeedsFrameTick(*inst)) {
        inst->surface->requestRedraw();
      }
    }
  }
}

void Bar::requestRedraw() {
  for (auto& inst : m_instances) {
    if (inst->surface != nullptr) {
      inst->surface->requestRedraw();
    }
  }
}

void Bar::requestLayout() {
  for (auto& inst : m_instances) {
    if (inst->surface != nullptr) {
      inst->surface->requestLayout();
    }
  }
}

void Bar::setAutoHideSuppressionCallback(std::function<bool(const BarInstance&)> callback) {
  m_autoHideSuppressionCallback = std::move(callback);
}

void Bar::reevaluateAutoHide() {
  for (const auto& instance : m_instances) {
    if (instance == nullptr
        || !barPointerHideAllowed(*instance)
        || instance->pointerInside
        || instance->attachedPopupCount > 0) {
      continue;
    }
    const bool suppressAutoHide =
        (m_autoHideSuppressionCallback != nullptr) ? m_autoHideSuppressionCallback(*instance) : false;
    if (suppressAutoHide || instance->hideOpacity <= 0.001F) {
      continue;
    }
    startHideFadeOut(*instance);
  }
}

void Bar::rearmTooltipForHoveredWidget() {
  if (m_hoveredInstance == nullptr || !m_hoveredInstance->pointerInside) {
    return;
  }
  auto* hovered = m_hoveredInstance->inputDispatcher.hoveredArea();
  if (hovered == nullptr || m_hoveredInstance->surface == nullptr) {
    return;
  }
  // Same path a real hover takes, so the usual show delay still applies: the
  // tooltip must not blink into existence the instant the panel disappears.
  TooltipManager::instance().onBarHoverChange(
      tooltipAreaForHover(*m_hoveredInstance, hovered), m_hoveredInstance->surface->layerSurface(),
      m_hoveredInstance->output
  );
}

void Bar::reevaluateAutoHideAfterPopup() {
  for (const auto& instance : m_instances) {
    if (instance == nullptr || instance->surface == nullptr) {
      continue;
    }
    wl_surface* const surface = instance->surface->wlSurface();
    instance->pointerInside = instanceAcceptsPointerInput(*instance)
        && m_platform != nullptr
        && surface != nullptr
        && m_platform->hasPointerPosition()
        && m_platform->lastPointerSurface() == surface;
    if (instance->pointerInside) {
      instance->lastPointerSx = static_cast<float>(m_platform->lastPointerX());
      instance->lastPointerSy = static_cast<float>(m_platform->lastPointerY());
      instance->inputDispatcher.pointerEnter(
          instance->lastPointerSx, instance->lastPointerSy, m_platform->lastInputSerial()
      );
      m_hoveredInstance = instance.get();
    } else {
      instance->inputDispatcher.pointerLeave();
      if (m_hoveredInstance == instance.get()) {
        m_hoveredInstance = nullptr;
      }
    }
    instance->surface->requestRedraw();
  }
  reevaluateAutoHide();
}

bool Bar::isRunning() const noexcept {
  return std::ranges::any_of(m_instances, [](const auto& inst) { return inst->surface && inst->surface->isRunning(); });
}

bool Bar::instanceEffectivelyVisible(const BarInstance& instance) const noexcept {
  if (barSupportsSlideBehavior(instance.barConfig)) {
    return instance.hideOpacity > 0.5F;
  }
  return instance.slideRoot == nullptr || instance.hideOpacity > 0.5F;
}

bool Bar::instanceAcceptsPointerInput(const BarInstance& instance) const noexcept {
  return !instance.ipcLayoutReleased && instance.body.width > 0 && instance.body.height > 0;
}

bool Bar::isVisible() const noexcept {
  return std::ranges::any_of(m_instances, [this](const auto& inst) { return instanceEffectivelyVisible(*inst); });
}

void Bar::clearInstancePointerState(BarInstance& instance) {
  instance.pointerInside = false;
  instance.inputDispatcher.pointerLeave();
  if (m_hoveredInstance == &instance) {
    m_hoveredInstance = nullptr;
  }
}

void Bar::setInstanceIpcVisible(BarInstance& instance, bool visible) {
  if (instance.surface == nullptr) {
    return;
  }
  instance.ipcLayoutReleased = !visible;
  if (!visible) {
    clearInstancePointerState(instance);
  }
  syncBarAutoHideInputRegion(instance);
  if (barSupportsSlideBehavior(instance.barConfig)) {
    if (visible) {
      revealAutoHideBar(instance);
    } else {
      startHideFadeOut(instance, true);
    }
    return;
  }
  if (instance.slideRoot == nullptr) {
    return;
  }
  ++instance.autoLayerTransitionGeneration;
  instance.animations.cancelForOwner(instance.slideRoot);
  instance.slideRoot->setOpacity(1.0F);
  const float current = instance.hideOpacity;
  const float target = visible ? 1.0F : 0.0F;
  instance.animations.animate(
      current, target, Style::animNormal, visible ? Easing::EaseOutCubic : Easing::EaseInQuad,
      [inst = &instance, this](float v) {
        inst->hideOpacity = v;
        syncBarSlideLayerTransform(*inst);
        syncBarSurfaceChrome(*inst);
      },
      [inst = &instance, this] {
        syncBarSlideLayerTransform(*inst);
        syncBarAutoHideInputRegion(*inst);
        syncBarSurfaceChrome(*inst);
        if (inst->surface != nullptr) {
          inst->surface->requestRedraw();
        }
        finishAutoLayerTransition(*inst);
      },
      instance.slideRoot
  );
  syncBarAutoHideInputRegion(instance);
  syncBarSurfaceChrome(instance);
  instance.surface->requestRedraw();
}

void Bar::applyIpcVisibility(bool visible) {
  for (const auto& instance : m_instances) {
    if (instance == nullptr) {
      continue;
    }
    setInstanceIpcVisible(*instance, visible);
    syncBarSurfaceChrome(*instance);
  }
  syncIdleInhibitorAnchors();
}

void Bar::syncIdleInhibitorAnchors() {
  if (m_idleInhibitor != nullptr) {
    m_idleInhibitor->resyncAnchorSurfaces();
  }
}

bool Bar::barContentVisuallyShown(const BarInstance& instance) const noexcept {
  if (instance.body.width <= 0 || instance.body.height <= 0) {
    return false;
  }
  constexpr float kShownThreshold = 0.02F;
  if (barSupportsSlideBehavior(instance.barConfig)) {
    return instance.hideOpacity > kShownThreshold;
  }
  return instance.slideRoot == nullptr || instance.hideOpacity > kShownThreshold;
}

bool Bar::shouldReserveExclusiveZone(const BarInstance& instance) const noexcept {
  return instance.body.width > 0
      && instance.body.height > 0
      && barShouldReserveExclusiveZone(
             instance.barConfig, instance.ipcLayoutReleased, barContentVisuallyShown(instance)
      );
}

void Bar::syncBarExclusiveZone(BarInstance& instance) {
  if (instance.surface == nullptr) {
    return;
  }
  const std::int32_t zone = shouldReserveExclusiveZone(instance) ? reservedBarExclusiveZone(instance.barConfig) : 0;
  instance.surface->setExclusiveZone(zone);
}

void Bar::syncBarSurfaceChrome(BarInstance& instance) {
  syncBarExclusiveZone(instance);
  applyBarMaterial(instance);
}

std::optional<LayerPopupParentContext> Bar::popupParentContextForSurface(wl_surface* surface) const noexcept {
  auto* instance = instanceForSurface(surface);
  if (instance == nullptr || instance->surface == nullptr) {
    return std::nullopt;
  }

  auto* layerSurface = instance->surface->layerSurface();
  const auto width = instance->surface->width();
  const auto height = instance->surface->height();
  if (layerSurface == nullptr || width == 0 || height == 0) {
    return std::nullopt;
  }

  return LayerPopupParentContext{
      .surface = instance->surface->wlSurface(),
      .attach = LayerShell::popupAttach(layerSurface),
      .output = instance->output,
      .width = width,
      .height = height,
  };
}

std::optional<LayerPopupParentContext> Bar::preferredPopupParentContext(wl_output* output) const noexcept {
  BarInstance* instance = instanceForOutput(output);
  if (instance == nullptr && !m_instances.empty()) {
    instance = m_instances.front().get();
  }
  return instance != nullptr && instance->surface != nullptr
      ? popupParentContextForSurface(instance->surface->wlSurface())
      : std::nullopt;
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
    if (instance->output != output
        || !instance->barConfig.enabled
        || instance->surface == nullptr
        || !instanceAcceptsPointerInput(*instance)) {
      continue;
    }
    const auto origin = surfaceOriginForOutputLocal(*instance, *info);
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
  dispatchBarDeadZoneGesture(
      *nearest, pollen::desktop::bar::Gesture::Right, x - nearestOrigin.first, y - nearestOrigin.second, m_platform,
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
    const auto [x, y] = surfaceOriginForOutputLocal(*instance, *wlOutput);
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
    if (instance == nullptr || instance->surface == nullptr || !instanceAcceptsPointerInput(*instance)) {
      continue;
    }
    if (!barContentVisuallyShown(*instance)) {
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
  if (instance == nullptr
      || instance->surface == nullptr
      || !instance->barConfig.enabled
      || instance->surface->wlSurface() == nullptr) {
    return nullptr;
  }
  if (instance->ipcLayoutReleased
      || (!barSupportsSlideBehavior(instance->barConfig) && !instanceEffectivelyVisible(*instance))) {
    return nullptr;
  }
  // Exclusive bars stack in creation order. Keep the opening widget's anchor and focus,
  // but join the panel to the surface it touches on the desktop side of the stack.
  if (shouldReserveExclusiveZone(*instance)) {
    for (const auto& other : m_instances) {
      if (other->output == output
          && other->barIndex > instance->barIndex
          && other->barConfig.position == instance->barConfig.position
          && !other->barConfig.fitContent
          && effectiveBarLayer(*other) == effectiveBarLayer(*instance)
          && other->materialReady
          && shouldReserveExclusiveZone(*other)) {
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
         .layer = effectiveBarLayer(*instance),
         .joinable = sized && panelHostSurface(output, config.name) != nullptr,
         .reserves = sized
             && barShouldReserveExclusiveZone(config, instance->ipcLayoutReleased, barContentVisuallyShown(*instance))}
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
    const LayerShellLayer layer = restingBarLayer(instance->barConfig);
    if (static_cast<std::uint32_t>(layer) > static_cast<std::uint32_t>(highest)) {
      highest = layer;
    }
  }
  return highest;
}

void Bar::setAttachedPanelOpen(wl_output* output, std::string_view barName, bool open) {
  BarInstance* instance = instanceForBar(output, barName);
  if (instance == nullptr || instance->surface == nullptr || instance->attachedPanelOpen == open) {
    return;
  }
  instance->attachedPanelOpen = open;
  instance->autoLayerDemotionPending = false;
  ++instance->autoLayerTransitionGeneration;
  if (instance->barConfig.layer == "auto") {
    if (!open && barSupportsSlideBehavior(instance->barConfig) && instance->hideOpacity > 0.0F) {
      const bool suppressAutoHide =
          m_autoHideSuppressionCallback != nullptr && m_autoHideSuppressionCallback(*instance);
      const bool shouldHide = barPointerHideAllowed(*instance)
          && !instance->pointerInside
          && instance->attachedPopupCount == 0
          && !suppressAutoHide;
      if (shouldHide || instance->hideOpacity < 1.0F) {
        instance->autoLayerDemotionPending = true;
        if (shouldHide) {
          startHideFadeOut(*instance);
        } else {
          revealAutoHideBar(*instance);
        }
        return;
      }
    }
    instance->surface->setLayer(effectiveBarLayer(*instance));
  }
}

void Bar::finishAutoLayerTransition(BarInstance& instance) {
  // A scheduled delayed hide means the bar has not reached its final state yet.
  if (!instance.autoLayerDemotionPending || instance.surface == nullptr || instance.autoHideDelayTimer.active()) {
    return;
  }
  syncBarSlideLayerTransform(instance);
  syncBarAutoHideInputRegion(instance);
  syncBarSurfaceChrome(instance);
  instance.autoLayerSettledGeneration = instance.autoLayerTransitionGeneration;
  instance.surface->requestRedraw();
  instance.surface->requestFrameTick();
}

bool Bar::isAttachedPanelBarSettled(wl_output* output, std::string_view barName) const noexcept {
  const BarInstance* instance = instanceForBar(output, barName);
  return instance != nullptr && instance->materialReady;
}

void Bar::revealAutoHideForAttachedPanel(wl_output* output, std::string_view barName) {
  BarInstance* instance = instanceForBar(output, barName);
  if (instance != nullptr) {
    revealAutoHideBar(*instance);
  }
}

void Bar::beginAttachedPopup(wl_surface* surface) {
  auto* instance = instanceForSurface(surface);
  if (instance == nullptr) {
    return;
  }
  ++instance->attachedPopupCount;
  syncBarAutoHideInputRegion(*instance);
  instance->surface->requestRedraw();
}

void Bar::endAttachedPopup(wl_surface* surface) {
  auto* instance = instanceForSurface(surface);
  if (instance == nullptr) {
    return;
  }
  if (instance->attachedPopupCount > 0) {
    --instance->attachedPopupCount;
  }
  if (instance->attachedPopupCount == 0) {
    syncBarAutoHideInputRegion(*instance);
    reevaluateAutoHideAfterPopup();
  }
}

void Bar::show() { applyIpcVisibility(true); }

void Bar::hide() { applyIpcVisibility(false); }

void Bar::suppressDisplay() {
  if (m_overlayDisplaySuppressed) {
    return;
  }
  m_overlayDisplaySuppressed = true;
  m_wasVisibleBeforeOverlaySuppress = isVisible();
  hide();
}

void Bar::unsuppressDisplay() {
  if (!m_overlayDisplaySuppressed) {
    return;
  }
  m_overlayDisplaySuppressed = false;
  if (m_wasVisibleBeforeOverlaySuppress) {
    show();
  }
}

void Bar::toggle() {
  const bool anyEffectivelyVisible = std::ranges::any_of(m_instances, [this](const auto& inst) {
    return inst != nullptr && instanceEffectivelyVisible(*inst);
  });

  applyIpcVisibility(!anyEffectivelyVisible);
}

void Bar::syncInstances() {
  const auto& outputs = m_platform->outputs();
  const auto& bars = m_config->config().bars;

  const auto geometryChanged = [](const BarInstance& instance, const WaylandOutput& output) {
    return instance.outputLogicalX != output.logicalX
        || instance.outputLogicalY != output.logicalY
        || instance.outputLogicalWidth != output.effectiveLogicalWidth()
        || instance.outputLogicalHeight != output.effectiveLogicalHeight();
  };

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
    if (output != outputs.end() && output->done && output->hasUsableGeometry() && geometryChanged(*instance, *output)) {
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
      if (inst->surface != nullptr) {
        m_surfaceMap.erase(inst->surface->wlSurface());
      }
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

  syncIdleInhibitorAnchors();
  reevaluateSmartAutoHide();
}

void Bar::createInstance(const WaylandOutput& output, std::size_t barIndex, const BarConfig& barConfig) {
  auto instance = std::make_unique<BarInstance>();
  instance->outputName = output.name;
  instance->output = output.output;
  instance->scale = output.scale;
  instance->outputLogicalX = output.logicalX;
  instance->outputLogicalY = output.logicalY;
  instance->outputLogicalWidth = output.effectiveLogicalWidth();
  instance->outputLogicalHeight = output.effectiveLogicalHeight();
  instance->barConfig = barConfig;
  instance->barIndex = barIndex;

  populateWidgets(*instance);
  const auto anchor = positionToAnchor(barConfig.position);
  const auto surfaceSpec = computeBarSurfaceSpec(barConfig, instance->inwardOutset);

  kLog.info(
      "creating #{} \"{}\" on {} ({}), thickness={} position={} reserve_space={} exclusive_zone={}", barIndex,
      barConfig.name, output.connectorName, output.description, barConfig.thickness, barConfig.position,
      barConfig.reserveSpace, surfaceSpec.exclusiveZone
  );

  auto surfaceConfig = LayerSurfaceConfig{
      .nameSpace = "pollen-bar-" + barConfig.name,
      .layer = restingBarLayer(barConfig),
      .anchor = anchor,
      .width = surfaceSpec.surfaceWidth,
      .height = surfaceSpec.surfaceHeight,
      .exclusiveZone = barConfig.fitContent ? 0 : surfaceSpec.exclusiveZone,
      .marginTop = surfaceSpec.marginTop,
      .marginRight = surfaceSpec.marginRight,
      .marginBottom = surfaceSpec.marginBottom,
      .marginLeft = surfaceSpec.marginLeft,
      .defaultHeight = surfaceSpec.surfaceHeight,
  };

  instance->surface = std::make_unique<LayerSurface>(m_platform->wayland(), std::move(surfaceConfig));
  instance->surface->setRenderContext(m_renderContext);

  auto* inst = instance.get();
  instance->surface->setConfigureCallback([this, inst](std::uint32_t width, std::uint32_t height) {
    buildScene(*inst, width, height);
  });
  instance->surface->setPrepareFrameCallback([this, inst](bool needsUpdate, bool needsLayout) {
    prepareFrame(*inst, needsUpdate, needsLayout);
  });
  instance->surface->setFrameTickCallback([this, inst](float deltaMs) {
    tickWidgets(inst->startWidgets, deltaMs);
    tickWidgets(inst->centerWidgets, deltaMs);
    tickWidgets(inst->endWidgets, deltaMs);
    if (inst->inwardOutset > 0) {
      syncBarAutoHideInputRegion(*inst);
    }
    if (inst->autoLayerSettledGeneration != inst->autoLayerTransitionGeneration) {
      return;
    }
    inst->autoLayerSettledGeneration.reset();
    // Frame work is followed by rendering, then deferred calls on the next loop iteration.
    DeferredCall::callLater([this, output = inst->output, barName = inst->barConfig.name,
                             generation = inst->autoLayerTransitionGeneration] {
      auto* currentInstance = instanceForBar(output, barName);
      if (currentInstance == nullptr
          || currentInstance->surface == nullptr
          || !currentInstance->autoLayerDemotionPending
          || currentInstance->attachedPanelOpen
          || currentInstance->autoLayerTransitionGeneration != generation) {
        return;
      }
      currentInstance->autoLayerDemotionPending = false;
      currentInstance->surface->setLayer(effectiveBarLayer(*currentInstance));
    });
  });

  instance->surface->setAnimationManager(&instance->animations);

  if (!instance->surface->initialize(output.output)) {
    kLog.warn("failed to initialize surface for output {}", output.name);
    return;
  }

  m_surfaceMap[instance->surface->wlSurface()] = instance.get();
  m_instances.push_back(std::move(instance));
}

void Bar::populateWidgets(BarInstance& instance) {
  instance.deadZoneBindings.resolve(
      pollen::desktop::bar::WidgetActionBindings::Inputs{
          .widgetDefaults = pollen::desktop::bar::deadZoneGestureDefaults(),
          .widgetActions = &instance.barConfig.deadZone.actions,
          .widgetContext = "bar." + instance.barConfig.name + ".dead_zone",
          .widgetName = instance.barConfig.name,
          .widgetType = "dead zone",
      }
  );
  {
    std::string summary;
    for (const auto gesture : pollen::desktop::bar::allGestures()) {
      const auto* action = instance.deadZoneBindings.find(gesture);
      if (action == nullptr) {
        continue;
      }
      if (!summary.empty()) {
        summary += ", ";
      }
      summary += std::format("{}={}", gestureConfigKey(gesture), action->commandLine());
    }
    // Runs once per bar per reload, mirroring the per-widget line: the first thing to check when a
    // dead zone binding does not fire.
    kLog.debug("bar.{}.dead_zone: {}", instance.barConfig.name, summary.empty() ? "no bindings" : summary);
  }

  const auto& widgetConfigs = m_config->config().widgets;
  // Creates one widget for `name`. When `groupSpec` is set the widget is a member of a capsule group and
  // takes the group's capsule style + foreground; otherwise it resolves its own per-widget/bar capsule.
  auto createWidget = [&](const std::string& name, const WidgetBarCapsuleSpec* groupSpec,
                          const std::optional<ColorSpec>* groupForeground, std::vector<std::unique_ptr<Widget>>& dest) {
    const WidgetConfig* wcPtr = nullptr;
    if (auto it = widgetConfigs.find(name); it != widgetConfigs.end()) {
      wcPtr = &it->second;
    }
    const std::string_view widgetType =
        wcPtr != nullptr && !wcPtr->type.empty() ? std::string_view(wcPtr->type) : std::string_view(name);
    const CommonWidgetOptions options =
        resolveCommonWidgetOptions(instance.barConfig, wcPtr, widgetType, instance.barConfig.scale);
    if (!options.enabled) {
      return;
    }
    auto widget = m_widgetFactory->create(
        name, instance.output, options.contentScale, instance.barConfig.position, instance.barConfig.name,
        static_cast<float>(instance.barConfig.widgetSpacing), options.enableScroll
    );
    if (widget == nullptr) {
      return;
    }
    widget->setConfigName(name);
    widget->applyCommonOptions(options, std::format("widget.{}", name));
    widget->setActionContext(
        IpcInvocationContext{
            .widgetName = name,
            .widgetType = wcPtr != nullptr ? wcPtr->type : name,
            .barName = instance.barConfig.name,
            .output = instance.output,
        }
    );
    widget->resolveGestureBindings(
        wcPtr != nullptr ? wcPtr->type : name, wcPtr, &instance.barConfig.actions,
        std::format("bar.{}", instance.barConfig.name), &m_actionDispatcher
    );
    widget->setBarCapsuleSpec(groupSpec != nullptr ? *groupSpec : options.capsule);
    widget->setBarCapsuleThickness(instance.barConfig.capsuleThickness);
    instance.inwardOutset = std::max(instance.inwardOutset, widget->inwardOutset(instance.barConfig));
    if (options.color.has_value()) {
      widget->setWidgetForeground(options.color);
    } else if (groupForeground != nullptr && groupForeground->has_value()) {
      widget->setWidgetForeground(*groupForeground);
    } else if (instance.barConfig.widgetColor.has_value()) {
      widget->setWidgetForeground(instance.barConfig.widgetColor);
    }
    if (options.iconColor.has_value()) {
      widget->setWidgetIconColor(options.iconColor);
    } else if (groupForeground != nullptr && groupForeground->has_value()) {
      widget->setWidgetIconColor(*groupForeground);
    } else if (instance.barConfig.widgetIconColor.has_value()) {
      widget->setWidgetIconColor(instance.barConfig.widgetIconColor);
    }
    dest.push_back(std::move(widget));
  };

  // Expands a lane's entries: group tokens become contiguous member widgets sharing the group's capsule.
  auto createWidgets = [&](const std::vector<std::string>& names, std::vector<std::unique_ptr<Widget>>& dest) {
    for (const auto& name : names) {
      if (isCapsuleGroupToken(name)) {
        const BarCapsuleGroupStyle* group = findBarCapsuleGroupStyle(instance.barConfig, capsuleGroupTokenId(name));
        if (group == nullptr) {
          kLog.warn("bar.{}: lane entry \"{}\" has no matching capsule_group", instance.barConfig.name, name);
          continue;
        }
        if (!group->enabled) {
          continue;
        }
        const WidgetBarCapsuleSpec groupSpec = capsuleSpecFromGroup(instance.barConfig, *group);
        for (const auto& member : group->members) {
          createWidget(member, &groupSpec, &group->foreground, dest);
        }
        continue;
      }
      createWidget(name, nullptr, nullptr, dest);
    }
  };

  instance.inwardOutset = 0;
  createWidgets(instance.barConfig.startWidgets, instance.startWidgets);
  createWidgets(instance.barConfig.centerWidgets, instance.centerWidgets);
  createWidgets(instance.barConfig.endWidgets, instance.endWidgets);

#ifndef NDEBUG
  // A fitted host must be able to disappear when its last configured widget is empty.
  if (instance.barConfig.fitContent) {
    return;
  }
  // Prepend a red "debug" pill to the end section if running a debug build
  auto debugWidget = m_widgetFactory->create(
      "debug_indicator", instance.output, instance.barConfig.scale, instance.barConfig.position,
      instance.barConfig.name, static_cast<float>(instance.barConfig.widgetSpacing)
  );
  if (debugWidget != nullptr) {
    debugWidget->setConfigName("debug_indicator");
    debugWidget->applyCommonOptions(
        resolveCommonWidgetOptions(instance.barConfig, nullptr, "debug_indicator", instance.barConfig.scale),
        "widget.debug_indicator"
    );
    debugWidget->create();
    instance.endWidgets.insert(instance.endWidgets.begin(), std::move(debugWidget));
  }
#endif
}

void Bar::attachWidgetsToSections(BarInstance& instance) {
  const bool isVertical = instance.barConfig.position == "left" || instance.barConfig.position == "right";
  const auto widgetSpacing = static_cast<float>(instance.barConfig.widgetSpacing);
  const bool hoverHighlight = instance.barConfig.hoverHighlight;

  instance.widgetByRoot.clear();
  instance.hoverHighlightWidget = nullptr;
  instance.peekWidget = nullptr;
  instance.widgetPeekDelayTimer.stop();
  if (instance.hoverUnderlay != nullptr) {
    while (!instance.hoverUnderlay->children().empty()) {
      instance.hoverUnderlay->removeChild(instance.hoverUnderlay->children().back().get());
    }
  }

  // Hover overlay: sits above the capsule fill (same zIndex, later sibling) and below the
  // content; fill/visibility are driven by the hover animation.
  auto addHoverBox = [hoverHighlight](Widget& widget, Node& shell) -> Box* {
    if (!hoverHighlight || !widget.wantsBarHoverHighlight()) {
      return nullptr;
    }
    Box* boxPtr = nullptr;
    shell.addChild(
        ui::box({
            .out = &boxPtr,
            .visible = false,
            .configure = [](Box& box) { box.setZIndex(-1); },
        })
    );
    widget.setBarHoverBox(boxPtr);
    return boxPtr;
  };

  auto attach = [&](std::vector<std::unique_ptr<Widget>>& widgets, std::vector<BarCapsuleRun>& capsuleRuns,
                    Flex* section) {
    if (section == nullptr) {
      return;
    }

    for (auto& widget : widgets) {
      widget->setAnimationManager(&instance.animations);
      widget->setAttachedPopupCallback([this, inst = &instance](bool open) {
        auto* surface = inst->surface->wlSurface();
        if (open) {
          beginAttachedPopup(surface);
        } else {
          endAttachedPopup(surface);
        }
      });
      widget->setUpdateCallback([surface = instance.surface.get()] {
        if (surface != nullptr) {
          surface->requestUpdate();
        }
      });
      widget->setRedrawCallback([surface = instance.surface.get()] {
        if (surface != nullptr) {
          surface->requestRedraw();
        }
      });
      widget->setFrameTickRequestCallback([surface = instance.surface.get()] {
        if (surface != nullptr) {
          surface->requestFrameTick();
        }
      });
      if (auto* plugin = dynamic_cast<PluginWidget*>(widget.get()); plugin != nullptr) {
        plugin->setUpdateDeferralCallback([] {
          auto* panel = PanelManager::current();
          return panel != nullptr && panel->isPanelTransitionActive();
        });
      }
      widget->setPanelToggleCallback([this, inst = &instance](
                                         std::string_view panelId, std::string_view context,
                                         std::optional<float> anchorSurfaceX, std::optional<float> anchorSurfaceY,
                                         Widget::PanelActivation activation
                                     ) {
        float anchorX = inst->lastPointerSx;
        float anchorY = inst->lastPointerSy;
        if (anchorSurfaceX.has_value()) {
          anchorX = *anchorSurfaceX;
        }
        if (anchorSurfaceY.has_value()) {
          anchorY = *anchorSurfaceY;
        }
        if (m_platform != nullptr && inst->output != nullptr) {
          if (const auto* out = m_platform->findOutputByWl(inst->output); out != nullptr && out->hasUsableGeometry()) {
            const auto [surfaceX, surfaceY] = surfaceOriginForOutputLocal(*inst, *out);
            anchorX += surfaceX;
            anchorY += surfaceY;
          }
        }
        PanelOpenRequest request{
            .output = inst->output,
            .anchorX = anchorX,
            .anchorY = anchorY,
            .hasExplicitAnchor = anchorSurfaceX.has_value() || anchorSurfaceY.has_value(),
            .hasAnchorPosition = true,
            .context = context,
            .sourceBarName = inst->barConfig.name
        };
        if (activation == Widget::PanelActivation::Open) {
          PanelManager::instance().openPanel(std::string(panelId), request);
        } else {
          PanelManager::instance().togglePanel(std::string(panelId), request);
        }
        if (PanelManager::instance().isOpenPanel(panelId)) {
          suppressTooltipForOpenPanel(panelId);
        }
      });
      if (auto* tray = dynamic_cast<TrayWidget*>(widget.get())) {
        tray->setHoverOverlayParent(instance.hoverUnderlay);
      }

      widget->create();
      if (widget->outerNode() != nullptr) {
        instance.widgetByRoot[widget->outerNode()] = widget.get();
      }
    }

    capsuleRuns.clear();

    auto addPlainWidget = [&](Widget& widget) {
      widget.setBarCapsuleScene(nullptr, nullptr);
      // No capsule: the hover pill lives on the bar-level underlay (unclipped, no layout
      // footprint) and is positioned after sections are laid out.
      if (hoverHighlight
          && instance.hoverUnderlay != nullptr
          && !widget.isBarClickThrough()
          && !widget.noGapAroundMe()) {
        addHoverBox(widget, *instance.hoverUnderlay);
      }
      auto* added = section->addChild(widget.releaseRoot());
      if (widget.noGapAroundMe()) {
        section->setChildGapExcluded(added, true);
      }
      if (widget.expandsInLane()) {
        added->setFlexGrow(1.0F);
      }
    };

    auto addSingleCapsule = [&](Widget& widget) {
      const auto& cap = widget.barCapsuleSpec();
      auto shell = ui::node({});
      Node* shellPtr = shell.get();
      shellPtr->setClipChildren(true);
      const float scale = widget.contentScale();
      Box* bgPtr = nullptr;
      auto capsuleBg = ui::box({
          .out = &bgPtr,
          .fill = scaleAlpha(cap.fill, cap.opacity),
          .configure = [&cap, scale](Box& bg) {
            if (cap.border.has_value()) {
              bg.setBorder(*cap.border, cap.borderWidth * scale);
            } else {
              bg.clearBorder();
            }
            bg.setZIndex(-1);
          },
      });
      shellPtr->addChild(std::move(capsuleBg));
      Box* hoverPtr = addHoverBox(widget, *shellPtr);
      shellPtr->addChild(widget.releaseRoot());
      widget.setBarCapsuleScene(shellPtr, bgPtr);
      if (auto* area = dynamic_cast<InputArea*>(widget.root())) {
        area->setTooltipAnchorNode(shellPtr);
      }
      capsuleRuns.push_back(
          BarCapsuleRun{
              .shell = shellPtr,
              .bg = bgPtr,
              .container = nullptr,
              .content = widget.outerNode(),
              .spec = cap,
              .contentScale = widget.contentScale(),
              .widgets = {&widget},
              .hoverBoxes = hoverPtr != nullptr ? std::vector<Box*>{hoverPtr} : std::vector<Box*>{},
          }
      );
      auto* added = section->addChild(std::move(shell));
      if (widget.noGapAroundMe()) {
        section->setChildGapExcluded(added, true);
      }
      // The shell, not the widget root, is the lane's flex child.
      if (widget.expandsInLane()) {
        added->setFlexGrow(1.0F);
      }
    };

    // Members of the same group share one resolved style by construction (see resolveWidgetBarCapsuleSpec),
    // so adjacency + matching group ID is sufficient to merge. Per-widget scale does not split the group:
    // the run is sized from its largest member's scale below so a differently scaled member still fits.
    auto canJoinCapsuleGroup = [](const Widget& first, const Widget& next) {
      const auto& firstSpec = first.barCapsuleSpec();
      const auto& nextSpec = next.barCapsuleSpec();
      return firstSpec.enabled
          && nextSpec.enabled
          && !first.isAnchor()
          && !next.isAnchor()
          && !firstSpec.group.empty()
          && firstSpec.group == nextSpec.group;
    };

    std::size_t index = 0;
    while (index < widgets.size()) {
      auto& widget = widgets[index];
      if (widget->root() == nullptr) {
        ++index;
        continue;
      }

      const auto& cap = widget->barCapsuleSpec();
      if (!cap.enabled) {
        addPlainWidget(*widget);
        ++index;
        continue;
      }

      if (widget->isAnchor() || cap.group.empty()) {
        addSingleCapsule(*widget);
        ++index;
        continue;
      }

      std::size_t runEnd = index + 1;
      while (runEnd < widgets.size()
             && widgets[runEnd] != nullptr
             && widgets[runEnd]->root() != nullptr
             && canJoinCapsuleGroup(*widget, *widgets[runEnd])) {
        ++runEnd;
      }

      if (runEnd - index < 2) {
        addSingleCapsule(*widget);
        ++index;
        continue;
      }

      auto shell = ui::node({});
      Node* shellPtr = shell.get();
      shellPtr->setClipChildren(true);
      const float scale = widget->contentScale();
      Box* bgPtr = nullptr;
      auto capsuleBg = ui::box({
          .out = &bgPtr,
          .fill = scaleAlpha(cap.fill, cap.opacity),
          .configure = [&cap, scale](Box& bg) {
            if (cap.border.has_value()) {
              bg.setBorder(*cap.border, cap.borderWidth * scale);
            } else {
              bg.clearBorder();
            }
            bg.setZIndex(-1);
          },
      });
      shellPtr->addChild(std::move(capsuleBg));

      // Visual order: with accordion + Start direction the always-visible first member sits last,
      // so the hidden members unfold before it along the lane's main axis. Flex children,
      // run.widgets and run.hoverBoxes must all follow this same order.
      const bool accordion = cap.accordion && (runEnd - index >= 2);
      const bool accordionStart = accordion && cap.accordionDirection == BarAccordionDirection::Start;
      std::vector<std::size_t> memberOrder;
      memberOrder.reserve(runEnd - index);
      if (accordionStart) {
        for (std::size_t memberIndex = index + 1; memberIndex < runEnd; ++memberIndex) {
          memberOrder.push_back(memberIndex);
        }
        memberOrder.push_back(index);
      } else {
        for (std::size_t memberIndex = index; memberIndex < runEnd; ++memberIndex) {
          memberOrder.push_back(memberIndex);
        }
      }

      std::vector<Box*> hoverBoxes;
      if (hoverHighlight) {
        hoverBoxes.reserve(memberOrder.size());
        for (const std::size_t memberIndex : memberOrder) {
          hoverBoxes.push_back(
              instance.hoverUnderlay != nullptr ? addHoverBox(*widgets[memberIndex], *instance.hoverUnderlay) : nullptr
          );
        }
      }

      auto inner = ui::flex(
          isVertical ? FlexDirection::Vertical : FlexDirection::Horizontal,
          {
              .align = FlexAlign::Center,
              .gap = cap.widgetSpacing.value_or(widgetSpacing),
          }
      );
      Flex* innerPtr = inner.get();
      // Accordion members are clipped to the reveal window, not the padded shell: the capsule
      // padding is wider than the member gap at larger padding values, which would otherwise leave
      // the next member's leading edge showing inside the collapsed pill.
      Node* clipPtr = nullptr;
      if (accordion) {
        auto clip = ui::node({});
        clipPtr = clip.get();
        clipPtr->setClipChildren(true);
        clipPtr->addChild(std::move(inner));
        shellPtr->addChild(std::move(clip));
      } else {
        shellPtr->addChild(std::move(inner));
      }

      BarCapsuleRun run;
      run.shell = shellPtr;
      run.bg = bgPtr;
      run.container = innerPtr;
      run.content = innerPtr;
      run.spec = cap;
      run.contentScale = widget->contentScale();
      run.hoverBoxes = std::move(hoverBoxes);
      run.accordion = accordion;
      run.accordionDurationMs = cap.accordionDurationMs.value_or(static_cast<float>(kBarRevealDurationMs));
      run.accordionDelayMs = cap.accordionDelayMs.value_or(static_cast<float>(kBarRevealDelayMs));
      run.accordionClip = clipPtr;
      run.accordionDirection = cap.accordionDirection;

      for (const std::size_t memberIndex : memberOrder) {
        auto& member = widgets[memberIndex];
        member->setBarCapsuleScene(shellPtr, bgPtr);
        run.widgets.push_back(member.get());
        auto* added = innerPtr->addChild(member->releaseRoot());
        if (auto* area = dynamic_cast<InputArea*>(member->root())) {
          area->setTooltipAnchorNode(shellPtr);
        }
        if (member->noGapAroundMe()) {
          innerPtr->setChildGapExcluded(added, true);
        }
      }

      capsuleRuns.push_back(std::move(run));
      section->addChild(std::move(shell));
      index = runEnd;
    }
  };

  attach(instance.startWidgets, instance.startCapsuleRuns, instance.startSection);
  attach(instance.centerWidgets, instance.centerCapsuleRuns, instance.centerSection);
  attach(instance.endWidgets, instance.endCapsuleRuns, instance.endSection);
}

void Bar::updateWidgetHoverHighlight(BarInstance& instance, InputArea* hoveredArea) {
  Widget* target = widgetFromHoveredArea(instance, hoveredArea);
  if (target != nullptr && (target->barHoverBox() == nullptr || !target->wantsBarHoverTint())) {
    target = nullptr;
  }
  if (target == instance.hoverHighlightWidget) {
    return;
  }
  if (instance.hoverHighlightWidget != nullptr) {
    auto* previous = instance.hoverHighlightWidget;
    previous->animateHover(previous->barHoverBox(), false);
  }
  instance.hoverHighlightWidget = target;
  if (target != nullptr) {
    target->animateHover(target->barHoverBox(), true);
  }
}

void Bar::beginAccordionAnimation(BarInstance& instance, BarCapsuleRun& run, bool expanded) {
  run.accordionExpanded = expanded;
  instance.animations.cancelForOwner(run.shell);
  instance.animations.animate(
      run.accordionProgress, expanded ? 1.0F : 0.0F, run.accordionDurationMs, Easing::EaseOutCubic,
      [&run, surface = instance.surface.get()](float progress) {
        run.accordionProgress = progress;
        if (surface != nullptr) {
          surface->requestLayout();
        }
      },
      {}, run.shell
  );
}

void Bar::updateAccordionExpansion(BarInstance& instance, InputArea* hoveredArea) {
  Widget* target = widgetFromHoveredArea(instance, hoveredArea);

  bool changed = false;
  auto updateRuns = [&](std::vector<BarCapsuleRun>& runs) {
    for (auto& run : runs) {
      if (!run.accordion || run.shell == nullptr) {
        run.accordionDelayTimer.stop();
        continue;
      }
      const bool want = accordionRunWantsExpansion(instance, run, target);
      if (want == run.accordionExpanded) {
        run.accordionDelayTimer.stop();
        continue;
      }
      if (!want) {
        // Collapse stays immediate; a pending expand is void once the pointer leaves.
        run.accordionDelayTimer.stop();
        beginAccordionAnimation(instance, run, false);
        changed = true;
        continue;
      }
      // Expand honors accordion_delay_ms: arm a one-shot and re-verify hover when it fires, so a
      // pointer that already moved on never unfolds the group.
      if (run.accordionDelayMs <= 0.0F) {
        beginAccordionAnimation(instance, run, true);
        changed = true;
        continue;
      }
      if (run.accordionDelayTimer.active()) {
        continue;
      }
      run.accordionDelayTimer.start(
          std::chrono::milliseconds(static_cast<int>(run.accordionDelayMs)), [this, &instance, &run] {
            const Widget* nowTarget = widgetFromHoveredArea(instance, instance.inputDispatcher.hoveredArea());
            if (run.accordionExpanded || !accordionRunWantsExpansion(instance, run, nowTarget)) {
              return;
            }
            beginAccordionAnimation(instance, run, true);
            if (instance.surface != nullptr) {
              instance.surface->requestLayout();
            }
          }
      );
    }
  };
  updateRuns(instance.startCapsuleRuns);
  updateRuns(instance.centerCapsuleRuns);
  updateRuns(instance.endCapsuleRuns);
  // animate() only queues; the first tick needs a frame requested here.
  if (changed && instance.surface != nullptr) {
    instance.surface->requestLayout();
  }
}

void Bar::beginWidgetPeekAnimation(BarInstance& instance, Widget& widget, bool expanded) {
  widget.setPeekExpanded(expanded);
  instance.animations.cancelForOwner(widget.peekAnimationOwner());
  instance.animations.animate(
      widget.peekProgress(), expanded ? 1.0F : 0.0F, static_cast<float>(kBarRevealDurationMs), Easing::EaseOutCubic,
      [&widget, surface = instance.surface.get()](float progress) {
        widget.setPeekProgress(progress);
        if (surface != nullptr) {
          surface->requestLayout();
        }
      },
      {}, widget.peekAnimationOwner()
  );
  // animate() only queues; the first tick needs a frame requested here.
  if (instance.surface != nullptr) {
    instance.surface->requestLayout();
  }
}

void Bar::updateWidgetPeek(BarInstance& instance, InputArea* hoveredArea) {
  Widget* target = widgetFromHoveredArea(instance, hoveredArea);
  if (target != nullptr && !target->peekEnabled()) {
    target = nullptr;
  }
  if (target == instance.peekWidget) {
    return;
  }
  instance.widgetPeekDelayTimer.stop();
  // Collapse stays immediate; a pending reveal is void once the pointer moves on.
  if (instance.peekWidget != nullptr && instance.peekWidget->peekExpanded()) {
    beginWidgetPeekAnimation(instance, *instance.peekWidget, false);
  }
  instance.peekWidget = target;
  if (target == nullptr) {
    return;
  }
  if (target->peekDelayMs() <= 0.0F) {
    beginWidgetPeekAnimation(instance, *target, true);
    return;
  }
  instance.widgetPeekDelayTimer.start(
      std::chrono::milliseconds(static_cast<int>(target->peekDelayMs())), [this, &instance] {
        Widget* now = widgetFromHoveredArea(instance, instance.inputDispatcher.hoveredArea());
        if (now == nullptr || now != instance.peekWidget || now->peekExpanded()) {
          return;
        }
        beginWidgetPeekAnimation(instance, *now, true);
      }
  );
}

void Bar::rebuildInstanceContents(BarInstance& instance, const BarConfig& newConfig) {

  const bool restartHideDelay =
      instance.autoHideDelayTimer.active() && instance.barConfig.autoHideDelayMs != newConfig.autoHideDelayMs;
  if (restartHideDelay) {
    instance.autoHideDelayTimer.stop();
  }

  for (const auto* lane : {&instance.startWidgets, &instance.centerWidgets, &instance.endWidgets}) {
    for (const auto& widget : *lane) {
      widget->setAttachedPopupOpen(false);
    }
  }
  // Drop any pointer hover/capture state pointing into the widgets we're about
  // to destroy. Hover will be re-acquired on the next pointer motion.
  instance.inputDispatcher.pointerLeave();

  instance.barConfig = newConfig;

  // Detach old widget root nodes from their sections and destroy the widgets.
  // Widgets release their root into the section on creation, so the section
  // owns those nodes; clearing the section frees the scene tree.
  auto clearChildren = [](Node* node) {
    if (node == nullptr) {
      return;
    }
    while (!node->children().empty()) {
      node->removeChild(node->children().back().get());
    }
  };
  // Popup teardown may still touch its anchor. Destroy widgets before their nodes, as on output removal.
  instance.startWidgets.clear();
  instance.centerWidgets.clear();
  instance.endWidgets.clear();
  clearChildren(instance.startSection);
  clearChildren(instance.centerSection);
  clearChildren(instance.endSection);
  instance.startCapsuleRuns.clear();
  instance.centerCapsuleRuns.clear();
  instance.endCapsuleRuns.clear();

  // Refresh section-level layout knobs that may have changed (gap; direction
  // doesn't change because position is part of the surface-fields gate).
  const auto widgetSpacing = static_cast<float>(instance.barConfig.widgetSpacing);
  for (auto* section : {instance.startSection, instance.centerSection, instance.endSection}) {
    if (section != nullptr) {
      section->setGap(widgetSpacing);
    }
  }

  const int previousOutset = instance.inwardOutset;
  populateWidgets(instance);
  attachWidgetsToSections(instance);

  if (instance.surface != nullptr) {
    if (previousOutset != instance.inwardOutset) {
      const auto spec = computeBarSurfaceSpec(newConfig, instance.inwardOutset);
      instance.surface->requestSize(spec.surfaceWidth, spec.surfaceHeight);
    }
    if (instance.sceneRoot) {
      prepareFrame(instance, true, true);
      syncBarSurfaceChrome(instance);
      instance.surface->requestRedraw();
    }
  }
  if (restartHideDelay
      && !instance.pointerInside
      && instance.attachedPopupCount == 0
      && barPointerHideAllowed(instance)) {
    startHideFadeOut(instance);
  }
}

void Bar::tickWidgets(std::vector<std::unique_ptr<Widget>>& widgets, float deltaMs) { ::tickWidgets(widgets, deltaMs); }

bool Bar::widgetsNeedFrameTick(const std::vector<std::unique_ptr<Widget>>& widgets) {
  return ::widgetsNeedFrameTick(widgets);
}

bool Bar::instanceNeedsFrameTick(const BarInstance& instance) {
  return widgetsNeedFrameTick(instance.startWidgets)
      || widgetsNeedFrameTick(instance.centerWidgets)
      || widgetsNeedFrameTick(instance.endWidgets);
}

bool Bar::widgetsWantSecondTicks(const std::vector<std::unique_ptr<Widget>>& widgets) {
  return ::widgetsWantSecondTicks(widgets);
}

bool Bar::instanceWantsSecondTicks(const BarInstance& instance) {
  return widgetsWantSecondTicks(instance.startWidgets)
      || widgetsWantSecondTicks(instance.centerWidgets)
      || widgetsWantSecondTicks(instance.endWidgets);
}

bool Bar::wantsSecondTicks() const {
  return std::ranges::any_of(m_instances, [](const auto& instance) {
    return instance != nullptr && instanceWantsSecondTicks(*instance);
  });
}

void Bar::syncBarAutoHideInputRegion(BarInstance& instance) const {
  if (!instance.surface) {
    return;
  }
  auto& next = instance.nextInputRegion;
  next.clear();
  if (instanceAcceptsPointerInput(instance)) {
    barInputRegion(instance, next);
  }
  if (instance.inputRegion != next) {
    instance.surface->setInputRegion(next);
    if (!instance.inputRegion) {
      instance.inputRegion.emplace();
    }
    instance.inputRegion->swap(next);
  }
}

void Bar::revealAutoHideBar(BarInstance& instance) {
  if (instance.autoHideDisablePending || instance.ipcLayoutReleased) {
    return;
  }
  if (!barSupportsSlideBehavior(instance.barConfig) || instance.surface == nullptr || instance.slideRoot == nullptr) {
    return;
  }

  instance.autoHideDelayTimer.stop();
  ++instance.autoLayerTransitionGeneration;
  instance.animations.cancelForOwner(instance.slideRoot);
  const float current = instance.hideOpacity;
  wl_output* output = instance.output;
  const std::string barName = instance.barConfig.name;
  const auto notifyAttachedPanel = [this, inst = &instance, output, barName] {
    syncBarAutoHideInputRegion(*inst);
    if (inst->pointerInside && inst->attachedPopupCount == 0) {
      inst->inputDispatcher.syncPointerHover();
    }
    finishAutoLayerTransition(*inst);
    PanelManager::instance().onAttachedBarRevealSettled(output, barName);
  };

  constexpr float kSettledThreshold = 0.999F;
  if (current >= kSettledThreshold) {
    syncBarSurfaceChrome(instance);
    instance.surface->requestRedraw();
    notifyAttachedPanel();
    return;
  }

  instance.animations.animate(
      current, 1.0F, Style::animNormal, Easing::EaseOutCubic,
      [inst = &instance, this](float v) {
        inst->hideOpacity = v;
        syncBarSlideLayerTransform(*inst);
        syncBarSurfaceChrome(*inst);
      },
      notifyAttachedPanel, instance.slideRoot
  );
  syncBarAutoHideInputRegion(instance);
  syncBarSurfaceChrome(instance);
  instance.surface->requestRedraw();
}

void Bar::syncBarSlideLayerTransform(BarInstance& instance) const {
  if (instance.slideRoot == nullptr) {
    return;
  }
  if (instance.barConfig.autoHide
      || instance.barConfig.smartAutoHide
      || instance.ipcLayoutReleased
      || instance.hideOpacity < 0.999F) {
    const float t = 1.0F - instance.hideOpacity;
    instance.slideRoot->setPosition(instance.slideHiddenDx * t, instance.slideHiddenDy * t);
  } else {
    instance.slideRoot->setPosition(0.0F, 0.0F);
  }
}

void Bar::applyBarMaterial(BarInstance& instance) const {
  if (instance.surface == nullptr || instance.contentClip == nullptr) {
    return;
  }
  const auto& config = instance.barConfig;
  const bool settled = instance.hideOpacity >= 0.999F;
  if (instance.materialReady != settled) {
    instance.materialReady = settled;
    // Let the bar commit before an open panel binds to the replacement surface.
    if (instance.attachedPanelOpen) {
      DeferredCall::callLater([output = instance.output, name = config.name] {
        PanelManager::instance().onAttachedBarRevealSettled(output, name);
      });
    }
  }
  if (!barContentVisuallyShown(instance)) {
    instance.surface->clearMaterial();
    return;
  }
  auto material = shell::sharedMaterial(m_config->config().shell.material);
  material.edge = static_cast<int>(attached_panel::revealDirection(config.position));
  Node::absolutePosition(instance.contentClip, material.x, material.y);
  material.width = instance.contentClip->width();
  material.height = instance.contentClip->height();
  material.radii = {
      static_cast<float>(config.radiusTopLeft), static_cast<float>(config.radiusTopRight),
      static_cast<float>(config.radiusBottomRight), static_cast<float>(config.radiusBottomLeft)
  };
  material.concave = config.concaveEdgeCorners;
  instance.surface->setMaterial(material);
}

void Bar::startHideFadeOut(BarInstance& instance, bool immediate) {
  if (!instance.ipcLayoutReleased && (instance.autoHideDisablePending || instance.smartAutoHidePinnedVisible)) {
    return;
  }
  if (!immediate
      && instance.barConfig.autoHide
      && !instance.barConfig.smartAutoHide
      && instance.barConfig.autoHideDelayMs > 0) {
    if (!instance.autoHideDelayTimer.active()) {
      instance.autoHideDelayTimer.start(
          std::chrono::milliseconds(instance.barConfig.autoHideDelayMs), [this, inst = &instance] {
            if (inst->pointerInside || inst->attachedPopupCount > 0 || !barPointerHideAllowed(*inst)) {
              return;
            }
            const bool suppressed =
                (m_autoHideSuppressionCallback != nullptr) ? m_autoHideSuppressionCallback(*inst) : false;
            if (!suppressed) {
              startHideFadeOut(*inst, true);
            }
          }
      );
    }
    return;
  }
  instance.autoHideDelayTimer.stop();
  ++instance.autoLayerTransitionGeneration;
  instance.animations.cancelForOwner(instance.slideRoot);
  const float current = instance.hideOpacity;
  instance.animations.animate(
      current, 0.0F, Style::animNormal, Easing::EaseInQuad,
      [this, inst = &instance](float v) {
        inst->hideOpacity = v;
        syncBarSlideLayerTransform(*inst);
        syncBarSurfaceChrome(*inst);
      },
      [inst = &instance, this] {
        if (inst->surface == nullptr) {
          return;
        }
        syncBarAutoHideInputRegion(*inst);
        syncBarSurfaceChrome(*inst);
        inst->surface->requestRedraw();
        finishAutoLayerTransition(*inst);
      },
      instance.slideRoot
  );
  syncBarSurfaceChrome(instance);
  if (instance.surface != nullptr) {
    instance.surface->requestRedraw();
  }
}

void Bar::buildScene(BarInstance& instance, std::uint32_t width, std::uint32_t height) {
  uiAssertNotRendering("Bar::buildScene");
  if (m_renderContext == nullptr || instance.surface == nullptr) {
    return;
  }
  const bool firstFrame = !instance.sceneRoot;
  const auto w = static_cast<float>(width);
  const auto h = static_cast<float>(height);
  const auto widgetSpacing = static_cast<float>(instance.barConfig.widgetSpacing);
  const bool isBottom = instance.barConfig.position == "bottom";
  const bool isRight = instance.barConfig.position == "right";
  const bool isVertical = instance.barConfig.position == "left" || isRight;

  if (instance.sceneRoot == nullptr) {
    instance.sceneRoot = ui::node({});
    instance.sceneRoot->setAnimationManager(&instance.animations);
    instance.sceneRoot->setSize(w, h);

    auto slide = ui::node({});
    slide->setParticipatesInLayout(false);
    instance.slideRoot = instance.sceneRoot->addChild(std::move(slide));

    instance.paletteConn = paletteChanged().connect([this, inst = &instance] { applyBarMaterial(*inst); });

    auto contentClip = ui::node({});
    contentClip->setClipChildren(true);
    instance.contentClip = instance.slideRoot->addChild(std::move(contentClip));

    auto hoverUnderlay = ui::node({});
    hoverUnderlay->setHitTestVisible(false);
    hoverUnderlay->setSize(static_cast<float>(w), static_cast<float>(h));
    instance.hoverUnderlay = instance.slideRoot->addChild(std::move(hoverUnderlay));

    auto makeSlot = [&instance] {
      auto slot = ui::node({});
      slot->setClipChildren(true);
      return instance.contentClip->addChild(std::move(slot));
    };
    instance.startSlot = makeSlot();
    instance.centerSlot = makeSlot();
    instance.endSlot = makeSlot();

    // Create section boxes
    auto makeSection = [widgetSpacing, isVertical] {
      auto section = ui::flex(
          isVertical ? FlexDirection::Vertical : FlexDirection::Horizontal,
          {
              .align = FlexAlign::Center,
              .gap = widgetSpacing,
          }
      );
      section->setMirrorInRtl(false);
      return section;
    };

    instance.startSection = static_cast<Flex*>(instance.startSlot->addChild(makeSection()));
    instance.centerSection = static_cast<Flex*>(instance.centerSlot->addChild(makeSection()));
    instance.endSection = static_cast<Flex*>(instance.endSlot->addChild(makeSection()));

    attachWidgetsToSections(instance);

    // Wire up InputDispatcher for this instance
    instance.inputDispatcher.setSceneRoot(instance.sceneRoot.get());
    instance.inputDispatcher.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
      m_platform->setCursorShape(serial, shape);
    });
    instance.inputDispatcher.setHoverChangeCallback([this, inst = &instance](InputArea* /*old*/, InputArea* next) {
      if (next != nullptr) {
        next->setTooltipPlacement(tooltipPlacementAwayFromEdge(inst->barConfig.position));
      }
      TooltipManager::instance().onBarHoverChange(
          tooltipAreaForHover(*inst, next), inst->surface->layerSurface(), inst->output
      );
      updateWidgetHoverHighlight(*inst, next);
      updateWidgetPeek(*inst, next);
      updateAccordionExpansion(*inst, next);
    });

    if (instance.barConfig.smartAutoHide && m_platform != nullptr) {
      instance.smartAutoHidePinnedVisible =
          shell::smart_auto_hide::smartWantsPinnedVisible(*m_platform, instance.output);
    }
    if (instance.barConfig.isAutoHideEnabled()) {
      instance.slideRoot->setOpacity(1.0F);
      const bool startHidden =
          instance.barConfig.smartAutoHide ? !instance.smartAutoHidePinnedVisible : instance.barConfig.autoHide;
      instance.hideOpacity = startHidden && !instance.attachedPanelOpen ? 0.0F : 1.0F;
    } else {
      instance.slideRoot->setOpacity(1.0F);
      instance.hideOpacity = 1.0F;
    }

    if (instance.ipcLayoutReleased) {
      instance.hideOpacity = 0.0F;
    }
    instance.surface->setSceneRoot(instance.sceneRoot.get());
  }

  // Update root size on reconfigure
  instance.sceneRoot->setSize(w, h);
  if (instance.slideRoot != nullptr) {
    instance.slideRoot->setSize(w, h);
  }
  if (instance.hoverUnderlay != nullptr) {
    instance.hoverUnderlay->setSize(w, h);
  }

  // IPC hide also has to cross the external margin of a floating bar.
  const float travel =
      (isVertical ? w : h) + static_cast<float>(barEdgeLayerMargin(instance.barConfig)) + kAutoHideSlideExtraPx;
  instance.slideHiddenDx = isVertical ? (isRight ? travel : -travel) : 0.0F;
  instance.slideHiddenDy = isVertical ? 0.0F : (isBottom ? travel : -travel);
  syncBarSlideLayerTransform(instance);

  prepareFrame(instance, firstFrame, true);
  syncBarSurfaceChrome(instance);
}

void Bar::prepareFrame(BarInstance& instance, bool needsUpdate, bool needsLayout) {
  if (!m_renderContext || !instance.surface || !instance.sceneRoot || (!needsUpdate && !needsLayout)) {
    return;
  }
  auto& target = instance.surface->renderTarget();
  if (!target.isReady() || !m_renderContext->makeCurrent(target)) {
    instance.surface->requestUpdate();
    return;
  }
  auto& renderer = target.renderer();
  if (needsUpdate) {
    for (const auto* lane : {&instance.startWidgets, &instance.centerWidgets, &instance.endWidgets}) {
      for (const auto& widget : *lane) {
        if (widget->root()) {
          widget->update(renderer);
        }
      }
    }
  }

  const auto previousBody = instance.body;
  layoutBarSections(instance, renderer);
  if (instance.body != previousBody) {
    syncBarSurfaceChrome(instance);
  }
  if (instance.pointerInside && instance.attachedPopupCount == 0) {
    instance.inputDispatcher.syncPointerHover();
  }
  syncBarAutoHideInputRegion(instance);
}

bool Bar::onPointerEvent(const PointerEvent& event) {
  bool consumed = false;
  BarInstance* targetInstance = nullptr;
  if (event.surface != nullptr) {
    targetInstance = instanceForSurface(event.surface);
  } else {
    targetInstance = m_hoveredInstance;
  }

  auto routeWidgetPopups = [&](BarInstance& instance) {
    auto routeGroup = [&](std::vector<std::unique_ptr<Widget>>& widgets) {
      for (auto& widget : widgets) {
        if (widget != nullptr && widget->onPointerEvent(event)) {
          return true;
        }
      }
      return false;
    };
    return routeGroup(instance.startWidgets) || routeGroup(instance.centerWidgets) || routeGroup(instance.endWidgets);
  };
  if (targetInstance != nullptr) {
    if (!instanceAcceptsPointerInput(*targetInstance)) {
      clearInstancePointerState(*targetInstance);
      return false;
    }
    if (routeWidgetPopups(*targetInstance)) {
      return true;
    }
  } else {
    for (const auto& instance : m_instances) {
      if (instance != nullptr && instanceAcceptsPointerInput(*instance) && routeWidgetPopups(*instance)) {
        return true;
      }
    }
  }

  if (targetInstance != nullptr && targetInstance->attachedPopupCount > 0) {
    switch (event.type) {
    case PointerEvent::Type::Enter:
      m_hoveredInstance = targetInstance;
      targetInstance->pointerInside = true;
      break;
    case PointerEvent::Type::Leave:
      targetInstance->pointerInside = false;
      if (m_hoveredInstance == targetInstance) {
        m_hoveredInstance = nullptr;
      }
      break;
    case PointerEvent::Type::Motion:
    case PointerEvent::Type::Button:
    case PointerEvent::Type::Axis:
      if (event.type == PointerEvent::Type::Button && event.button == BTN_RIGHT && event.pressed) {
        const auto sx = static_cast<float>(event.sx);
        const auto sy = static_cast<float>(event.sy);
        if (!handleBarDeadZoneButton(*targetInstance, sx, sy, event.button, m_platform, m_actionDispatcher)) {
          openPanelAtBarPointer(*targetInstance, sx, sy, m_platform, "control-center", "home", true);
        }
        return true;
      }
      break;
    }
    return false;
  }

  switch (event.type) {
  case PointerEvent::Type::Enter: {
    auto it = m_surfaceMap.find(event.surface);
    if (it == m_surfaceMap.end()) {
      break;
    }
    m_hoveredInstance = it->second;
    BarInstance* const entered = m_hoveredInstance;
    entered->lastPointerSx = static_cast<float>(event.sx);
    entered->lastPointerSy = static_cast<float>(event.sy);
    entered->pointerInside = true;
    entered->inputDispatcher.pointerEnter(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
    // pointerEnter can re-enter the Wayland event loop (tooltip popup work),
    // which may clear or change m_hoveredInstance before we dereference it.
    if (m_hoveredInstance != entered) {
      break;
    }
    if (barSupportsSlideBehavior(m_hoveredInstance->barConfig) && m_hoveredInstance->sceneRoot != nullptr) {
      revealAutoHideBar(*m_hoveredInstance);
    }
    break;
  }
  case PointerEvent::Type::Leave: {
    if (m_hoveredInstance != nullptr) {
      m_hoveredInstance->pointerInside = false;
      m_hoveredInstance->inputDispatcher.pointerLeave();
      syncBarAutoHideInputRegion(*m_hoveredInstance);
      updateAccordionExpansion(*m_hoveredInstance, nullptr);
      updateWidgetPeek(*m_hoveredInstance, nullptr);
      const bool suppressAutoHide =
          (m_autoHideSuppressionCallback != nullptr) ? m_autoHideSuppressionCallback(*m_hoveredInstance) : false;
      if (barPointerHideAllowed(*m_hoveredInstance) && !suppressAutoHide) {
        startHideFadeOut(*m_hoveredInstance);
      }
      m_hoveredInstance = nullptr;
    }
    break;
  }
  case PointerEvent::Type::Motion: {
    if (m_hoveredInstance == nullptr) {
      break;
    }
    BarInstance* const hovered = m_hoveredInstance;
    hovered->lastPointerSx = static_cast<float>(event.sx);
    hovered->lastPointerSy = static_cast<float>(event.sy);
    hovered->inputDispatcher.pointerMotion(static_cast<float>(event.sx), static_cast<float>(event.sy), 0);
    // pointerMotion can re-enter the Wayland event loop (tooltip popup work),
    // which may clear or change m_hoveredInstance before we dereference it.
    if (m_hoveredInstance != hovered) {
      break;
    }
    updateAccordionExpansion(*hovered, hovered->inputDispatcher.hoveredArea());
    break;
  }
  case PointerEvent::Type::Button: {
    if (m_hoveredInstance == nullptr) {
      break;
    }
    m_hoveredInstance->lastPointerSx = static_cast<float>(event.sx);
    m_hoveredInstance->lastPointerSy = static_cast<float>(event.sy);
    const auto sx = static_cast<float>(event.sx);
    const auto sy = static_cast<float>(event.sy);
    bool pressed = event.pressed;
    consumed = m_hoveredInstance->inputDispatcher.pointerButton(
        sx, sy, event.button, pressed, event.serial, event.time, event.touch
    );
    if (pressed
        && !consumed
        && handleBarDeadZoneButton(*m_hoveredInstance, sx, sy, event.button, m_platform, m_actionDispatcher)) {
      consumed = true;
    }

    break;
  }
  case PointerEvent::Type::Axis: {
    if (m_hoveredInstance == nullptr) {
      break;
    }
    m_hoveredInstance->lastPointerSx = static_cast<float>(event.sx);
    m_hoveredInstance->lastPointerSy = static_cast<float>(event.sy);
    const auto sx = static_cast<float>(event.sx);
    const auto sy = static_cast<float>(event.sy);
    const bool axisConsumed = m_hoveredInstance->inputDispatcher.pointerAxis(
        sx, sy, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines,
        event.axisGestureSerial
    );
    if (!axisConsumed) {
      handleBarDeadZoneAxis(*m_hoveredInstance, sx, sy, event, m_platform, m_actionDispatcher);
    }
    break;
  }
  }

  // Trigger redraw if any widget changed visual state
  if (m_hoveredInstance != nullptr
      && m_hoveredInstance->sceneRoot != nullptr
      && (m_hoveredInstance->sceneRoot->paintDirty() || m_hoveredInstance->sceneRoot->layoutDirty())) {
    if (m_hoveredInstance->sceneRoot->layoutDirty()) {
      m_hoveredInstance->surface->requestLayout();
    } else {
      m_hoveredInstance->surface->requestRedraw();
    }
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

BarInstance* Bar::instanceForOutput(wl_output* output) const noexcept { return instanceForBar(output, {}); }

BarInstance* Bar::instanceForBar(wl_output* output, std::string_view barName) const noexcept {
  if (output == nullptr) {
    return nullptr;
  }

  for (const auto& instance : m_instances) {
    if (instance == nullptr || instance->output != output || instance->surface == nullptr) {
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
      if (instance != nullptr && matchesBar(*instance)) {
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
    if (instance == nullptr || instance->output == nullptr || !matchesBar(*instance)) {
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

void Bar::applyTransientAutoHide(BarInstance& instance, bool enabled, bool smart) {
  auto applySurfaceSpec = [](BarInstance& inst) {
    if (inst.surface == nullptr) {
      return;
    }
    const auto spec = computeBarSurfaceSpec(inst.barConfig, inst.inwardOutset);
    inst.surface->setMargins(spec.marginTop, spec.marginRight, spec.marginBottom, spec.marginLeft);
    inst.surface->requestSize(spec.surfaceWidth, spec.surfaceHeight);
  };

  instance.ipcLayoutReleased = false;
  instance.autoHideDisablePending = false;
  ++instance.autoLayerTransitionGeneration;
  instance.autoHideDelayTimer.stop();
  instance.animations.cancelForOwner(instance.slideRoot);

  instance.barConfig.autoHide = enabled;
  instance.barConfig.smartAutoHide = smart;

  if (enabled || smart) {
    applySurfaceSpec(instance);
    if (instance.slideRoot != nullptr) {
      instance.slideRoot->setOpacity(1.0F);
    }
    const bool suppressAutoHide =
        (m_autoHideSuppressionCallback != nullptr) ? m_autoHideSuppressionCallback(instance) : false;
    if (instance.pointerInside || instance.attachedPopupCount > 0 || suppressAutoHide) {
      revealAutoHideBar(instance);
    } else {
      startHideFadeOut(instance, true);
    }
    return;
  }

  if (instance.barConfig.autoHide && instance.hideOpacity < 0.999F) {
    const float current = instance.hideOpacity;
    instance.autoHideDisablePending = true;
    instance.animations.animate(
        current, 1.0F, Style::animNormal, Easing::EaseOutCubic,
        [this, inst = &instance](float v) {
          inst->hideOpacity = v;
          syncBarSlideLayerTransform(*inst);
          syncBarSurfaceChrome(*inst);
        },
        [this, inst = &instance, applySurfaceSpec] {
          inst->autoHideDisablePending = false;
          inst->barConfig.autoHide = false;
          applySurfaceSpec(*inst);
          syncBarSlideLayerTransform(*inst);
          syncBarAutoHideInputRegion(*inst);
          syncBarSurfaceChrome(*inst);
          if (inst->surface != nullptr) {
            inst->surface->requestRedraw();
          }
          finishAutoLayerTransition(*inst);
        },
        instance.slideRoot
    );
    if (instance.surface != nullptr) {
      instance.surface->requestRedraw();
    }
    return;
  }

  instance.barConfig.autoHide = false;
  instance.autoHideDisablePending = false;
  instance.hideOpacity = 1.0F;
  if (instance.slideRoot != nullptr) {
    instance.slideRoot->setOpacity(1.0F);
  }
  applySurfaceSpec(instance);
  syncBarSlideLayerTransform(instance);
  syncBarAutoHideInputRegion(instance);
  syncBarSurfaceChrome(instance);
  finishAutoLayerTransition(instance);
  if (instance.surface != nullptr) {
    instance.surface->requestRedraw();
  }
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
    for (const auto* section : {&instance->startWidgets, &instance->centerWidgets, &instance->endWidgets}) {
      if (auto* dock = findIn(*section); dock != nullptr) {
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
      const bool visible = requested ? *requested : std::ranges::none_of(*targets, [this](const BarInstance* instance) {
        return instanceEffectivelyVisible(*instance);
      });
      for (BarInstance* instance : *targets) {
        setInstanceIpcVisible(*instance, visible);
        syncBarSurfaceChrome(*instance);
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
      instance->barConfig.reserveSpace = !instance->barConfig.reserveSpace;
      syncBarExclusiveZone(*instance);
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
      applyTransientAutoHide(*instance, enabled, value == "smart");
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
      if (instance->surface == nullptr) {
        continue;
      }
      instance->barConfig.layer = layer;
      if (layer != "auto") {
        instance->autoLayerDemotionPending = false;
        ++instance->autoLayerTransitionGeneration;
      }
      instance->surface->setLayer(effectiveBarLayer(*instance));
      PanelManager::instance().onAttachedBarLayerChanged(instance->output, instance->barConfig.name, layer);
    }
    return {};
  });
}
