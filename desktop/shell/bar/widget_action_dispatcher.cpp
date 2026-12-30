#include "shell/bar/widget_action_dispatcher.h"

#include "core/log.h"
#include "ipc/ipc_service.h"
#include "system/process/process.h"

#include <algorithm>
#include <array>
#include <utility>

namespace pollen::desktop::bar {

  namespace {

    constexpr Logger kLog("bar.actions");
    constexpr std::array kAnchoredPanelVerbs{
        pollen::desktop::cli::msg::panelToggle.name, pollen::desktop::cli::msg::panelOpen.name
    };

  } // namespace

  bool isAnchoredPanelVerb(std::string_view verb) noexcept { return std::ranges::contains(kAnchoredPanelVerbs, verb); }

  PanelVerbArgs parsePanelVerbArgs(std::span<const std::string> args) {
    if (args.empty()) {
      return {};
    }
    PanelVerbArgs result{.panelId = args.front()};
    for (std::size_t i = 1; i < args.size(); ++i) {
      if (i > 1) {
        result.panelContext.push_back(' ');
      }
      result.panelContext += args[i];
    }
    return result;
  }

  namespace {

    // Not every gesture surface is a widget: the bar empty space dispatches with no widget name.
    std::string sourceLabel(const IpcInvocationContext& context) {
      if (!context.widgetName.empty()) {
        return std::format("widget '{}'", context.widgetName);
      }
      if (!context.barName.empty()) {
        return std::format("bar '{}' empty space", context.barName);
      }
      return "bar gesture";
    }

  } // namespace

  bool WidgetActionDispatcher::cycles(const WidgetAction& action) const noexcept {
    return action.kind == WidgetAction::Kind::Ipc && m_ipc != nullptr && m_ipc->handlerCycles(action.verb);
  }

  bool WidgetActionDispatcher::run(const WidgetAction& action, const IpcInvocationContext& context) const {
    switch (action.kind) {
    case WidgetAction::Kind::None:
      return false;

    case WidgetAction::Kind::Exec:
      if (!process::launchApplicationCommand(action.args.front())) {
        kLog.warn("{}: failed to launch \"{}\"", sourceLabel(context), action.args.front());
        return false;
      }
      return true;

    case WidgetAction::Kind::Ipc: {
      if (m_ipc == nullptr) {
        kLog.warn("{}: no IPC service, dropping \"{}\"", sourceLabel(context), action.verb);
        return false;
      }
      const std::vector<std::string_view> args(action.args.begin(), action.args.end());
      const auto response = m_ipc->invoke(action.verb, args, context);
      if (!response) {
        kLog.warn("{}: \"{}\" -> {}", sourceLabel(context), action.commandLine(), response.error());
        return false;
      }
      return true;
    }
    }
    return false;
  }

} // namespace pollen::desktop::bar
