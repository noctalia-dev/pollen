#include "shell/bar/bar_empty_space.h"

#include "config/config_types.h"
#include "core/log.h"
#include "ipc/ipc_invocation_context.h"
#include "shell/bar/bar_hit_test.h"
#include "shell/bar/bar_instance.h"
#include "shell/bar/widget_action_dispatcher.h"
#include "shell/bar/widget_gesture_defaults.h"
#include "wayland/wayland_seat.h"

#include <format>
#include <string>

namespace {
  constexpr Logger kLog("bar");
} // namespace

void BarEmptySpace::resolve(const BarConfig& config) {
  m_bindings.resolve(
      pollen::desktop::bar::WidgetActionBindings::Inputs{
          .widgetDefaults = pollen::desktop::bar::emptySpaceGestureDefaults(),
          .widgetActions = &config.emptySpace.actions,
          .widgetContext = "bar." + config.name + ".empty_space",
          .widgetName = config.name,
          .widgetType = "empty space",
      }
  );
  {
    std::string summary;
    for (const auto gesture : pollen::desktop::bar::allGestures()) {
      const auto* action = m_bindings.find(gesture);
      if (action == nullptr) {
        continue;
      }
      if (!summary.empty()) {
        summary += ", ";
      }
      summary += std::format("{}={}", gestureConfigKey(gesture), action->commandLine());
    }
    // Runs once per bar per reload, mirroring the per-widget line: the first thing to check when a
    // empty space binding does not fire.
    kLog.debug("bar.{}.empty_space: {}", config.name, summary.empty() ? "no bindings" : summary);
  }
}

bool BarEmptySpace::run(
    BarInstance& instance, pollen::desktop::bar::Gesture gesture, float sx, float sy,
    const pollen::desktop::bar::WidgetActionDispatcher& dispatcher
) const {
  const auto* action = m_bindings.find(gesture);
  if (action == nullptr) {
    return false;
  }

  if (action->kind == pollen::desktop::bar::WidgetAction::Kind::Ipc
      && pollen::desktop::bar::isAnchoredPanelVerb(action->verb)) {
    const auto args = pollen::desktop::bar::parsePanelVerbArgs(action->args);
    if (args.panelId.empty()) {
      kLog.error(
          "bar.{}.empty_space.actions.{}: \"{}\" needs a panel id", instance.barConfig.name, gestureConfigKey(gesture),
          action->verb
      );
      return false;
    }
    instance.openPanelAt(sx, sy, args.panelId, args.panelContext, action->verb == "panel-toggle");
    return true;
  }

  // The dispatcher reports the command and the failure itself; repeating it here would double
  // every line on a held scroll.
  return dispatcher.run(*action, IpcInvocationContext{.barName = instance.barConfig.name, .output = instance.output});
}

bool BarEmptySpace::handleButton(
    BarInstance& instance, float sx, float sy, std::uint32_t button,
    const pollen::desktop::bar::WidgetActionDispatcher& dispatcher
) const {
  if (!isBarEmptySpace(instance, sx, sy)) {
    return false;
  }
  const auto gesture = pollen::desktop::bar::gestureForButton(button);
  if (!gesture.has_value()) {
    return false;
  }
  return run(instance, *gesture, sx, sy, dispatcher);
}

bool BarEmptySpace::handleAxis(
    BarInstance& instance, const PointerEvent& event, const pollen::desktop::bar::WidgetActionDispatcher& dispatcher
) {
  const auto sx = static_cast<float>(event.sx);
  const auto sy = static_cast<float>(event.sy);
  if (!isBarEmptySpace(instance, sx, sy)) {
    return false;
  }

  // Routed through a scene-less InputArea for detent accumulation. Cycle actions fire once per
  // gesture; other actions fire for every step, matching a widget's `scroll_repeat = "auto"`.
  m_axisSink.setOnAxisHandler([&](const InputArea::PointerData& data) {
    const auto gesture = pollen::desktop::bar::gestureForScroll(data.axis, data.scrollSteps());
    if (!gesture.has_value()) {
      return false;
    }
    const auto* action = m_bindings.find(*gesture);
    if (!data.scrollStepStartsGesture() && action != nullptr && dispatcher.cycles(*action)) {
      return true;
    }
    return run(instance, *gesture, sx, sy, dispatcher);
  });
  return m_axisSink.dispatchAxis(
      sx, sy, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines,
      event.axisGestureSerial
  );
}
