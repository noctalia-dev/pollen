#include "shell/bar/bar_ipc.h"

#include "cli/schema_msg.h"
#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "ipc/ipc_service.h"
#include "shell/bar/bar.h"
#include "shell/bar/widgets/dock/widget.h"
#include "shell/panel/panel_manager.h"
#include "umbriel/desktop_state.h"
#include "util/string_utils.h"

#include <algorithm>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {
  std::expected<std::vector<BarInstance*>, std::string> matchInstances(
      const Bar& bar, const Config& config, const umbriel::DesktopState& platform,
      std::span<const std::string_view> selectors
  ) {
    std::vector<BarInstance*> instances;
    std::string_view barName = selectors.empty() ? std::string_view{} : selectors.front();
    std::string_view monitorSelector = selectors.size() < 2 ? std::string_view{} : selectors[1];
    if (!barName.empty()) {
      const bool knownBar = std::ranges::contains(config.bars, barName, &BarConfig::name);
      if (!knownBar) {
        if (monitorSelector.empty()) {
          monitorSelector = barName;
          barName = {};
        } else {
          std::vector<std::string> knownBars;
          knownBars.reserve(config.bars.size());
          for (const auto& known : config.bars) {
            knownBars.push_back(known.name);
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
      for (const auto& instance : bar.instances()) {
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

    const std::string selector(monitorSelector);
    std::vector<std::string> outputMatches;
    std::vector<std::string> knownOutputs;
    for (const auto& output : platform.wayland().outputs()) {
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

    for (const auto& instance : bar.instances()) {
      if (!matchesBar(*instance)) {
        continue;
      }
      const auto it = std::find_if(
          platform.wayland().outputs().begin(), platform.wayland().outputs().end(),
          [&instance](const WaylandOutput& output) { return output.output == instance->output; }
      );
      if (it != platform.wayland().outputs().end() && it->connectorName == outputMatches.front()) {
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

  DockWidget* findDockWidget(const Bar& bar, const IpcInvocationContext& context) {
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

    for (const auto& instance : bar.instances()) {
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
} // namespace

void registerBarIpc(IpcService& ipc, Bar& bar, const ConfigService& config, const umbriel::DesktopState& platform) {
  const auto collect = [&bar, &config, &platform](std::span<const std::string_view> selectors) {
    return matchInstances(bar, config.config(), platform, selectors);
  };

  ipc.bindCycle(pollen::desktop::cli::msg::dockCycle, [&bar, &ipc](const IpcService::Args& args) -> IpcService::Result {
    // Order comes from the dock's own model (pins, grouping, per-monitor filter), so the
    // target is a widget instance rather than a global window list.
    const auto& context = ipc.invocationContext();
    if (!context.has_value() || context->widgetName.empty()) {
      return std::unexpected("dock-cycle must be invoked from a dock widget gesture");
    }
    auto* dock = findDockWidget(bar, *context);
    if (dock == nullptr) {
      return std::unexpected("no dock widget named '" + context->widgetName + "' on bar '" + context->barName + "'");
    }
    dock->cycleAdjacent(args.positionals.front() == "next" ? 1 : -1);
    return {};
  });

  const auto visibilityHandler = [&bar, collect](std::optional<bool> requested) {
    return [&bar, collect, requested](const IpcService::Args& args) -> IpcService::Result {
      auto targets = collect(args.positionals);
      if (!targets) {
        return std::unexpected(std::move(targets.error()));
      }
      const bool visible = requested
          ? *requested
          : std::ranges::none_of(*targets, [](const BarInstance* instance) { return instance->effectivelyVisible(); });
      for (BarInstance* instance : *targets) {
        bar.setInstanceVisible(*instance, visible);
      }
      return {};
    };
  };
  ipc.bind(pollen::desktop::cli::msg::barShow, visibilityHandler(true));
  ipc.bind(pollen::desktop::cli::msg::barHide, visibilityHandler(false));
  ipc.bind(pollen::desktop::cli::msg::barToggle, visibilityHandler(std::nullopt));

  ipc.bind(pollen::desktop::cli::msg::barReserveToggle, [collect](const IpcService::Args& args) -> IpcService::Result {
    auto targets = collect(args.positionals);
    if (!targets) {
      return std::unexpected(std::move(targets.error()));
    }
    for (BarInstance* instance : *targets) {
      instance->toggleReserveSpace();
    }
    return {};
  });

  ipc.bind(pollen::desktop::cli::msg::barAutoHideSet, [collect](const IpcService::Args& args) -> IpcService::Result {
    auto targets = collect(std::span(args.positionals).subspan(1));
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

  ipc.bind(pollen::desktop::cli::msg::barLayerSet, [collect](const IpcService::Args& args) -> IpcService::Result {
    auto targets = collect(std::span(args.positionals).subspan(1));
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
