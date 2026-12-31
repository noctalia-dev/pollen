#include "shell/bar/widget_reorder.h"

#include "config/config_service.h"

#include <algorithm>
#include <array>
#include <utility>

namespace pollen::desktop::bar {
  namespace {
    using Widgets = std::vector<std::string>;
    struct Lane {
      const char* key;
      Widgets BarConfig::* widgets;
    };
    constexpr std::array kLanes{
        Lane{"start", &BarConfig::startWidgets}, Lane{"center", &BarConfig::centerWidgets},
        Lane{"end", &BarConfig::endWidgets}
    };
  } // namespace

  bool canMoveWidget(const BarConfig& bar, shell::reorder::Move move) {
    const auto [from, to] = move;
    if (from.lane >= kLanes.size() || to.lane >= kLanes.size()) {
      return false;
    }
    const auto& source = bar.*kLanes[from.lane].widgets;
    const auto& destination = bar.*kLanes[to.lane].widgets;
    return shell::reorder::canMoveItem(source, from.index, destination, to.index)
        && (from.lane == to.lane || !std::ranges::contains(destination, source[from.index]));
  }

  bool moveWidget(ConfigService& config, const BarConfig& bar, shell::reorder::Move move) {
    if (!canMoveWidget(bar, move)) {
      return true;
    }
    const auto [from, to] = move;
    const bool sameLane = from.lane == to.lane;
    auto source = bar.*kLanes[from.lane].widgets;
    Widgets destination;
    if (!sameLane) {
      destination = bar.*kLanes[to.lane].widgets;
    }
    shell::reorder::moveItem(source, from.index, sameLane ? source : destination, to.index);

    const auto monitor = std::ranges::find(bar.monitorOverrides, bar.monitorName, &BarMonitorOverride::name);
    const bool local = monitor != bar.monitorOverrides.end()
        && (monitor->startWidgets || monitor->centerWidgets || monitor->endWidgets);
    const auto path = [&](std::size_t lane) -> std::vector<std::string> {
      if (local) {
        return {"bar", bar.name, "monitor", bar.monitorName, kLanes[lane].key};
      }
      return {"bar", bar.name, kLanes[lane].key};
    };
    std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> changes;
    changes.reserve(sameLane ? 1 : 2);
    changes.emplace_back(path(from.lane), std::move(source));
    if (!sameLane) {
      changes.emplace_back(path(to.lane), std::move(destination));
    }
    return config.setOverrides(changes);
  }
} // namespace pollen::desktop::bar
