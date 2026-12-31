#include "shell/bar/widget_reorder.h"

#include "config/config_service.h"
#include "config/widget_config.h"
#include "pollen-desktop-ipc/bar.h"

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

    std::vector<std::string> lanePath(const BarConfig& bar, std::size_t lane) {
      if (hasMonitorLayout(bar)) {
        return {"bar", bar.name, "monitor", bar.monitorName, kLanes[lane].key};
      }
      return {"bar", bar.name, kLanes[lane].key};
    }
  } // namespace

  bool hasMonitorLayout(const BarConfig& bar) {
    const auto monitor = std::ranges::find(bar.monitorOverrides, bar.monitorName, &BarMonitorOverride::name);
    return monitor != bar.monitorOverrides.end()
        && (monitor->startWidgets || monitor->centerWidgets || monitor->endWidgets);
  }

  std::string_view widgetEntry(const BarConfig& bar, shell::reorder::Position at) {
    if (at.lane >= kLanes.size()) {
      return {};
    }
    const auto& lane = bar.*kLanes[at.lane].widgets;
    return at.index < lane.size() ? std::string_view(lane[at.index]) : std::string_view{};
  }

  bool addWidget(ConfigService& config, const BarConfig& bar, shell::reorder::Position at, std::string type) {
    if (at.lane >= kLanes.size() || at.index > (bar.*kLanes[at.lane].widgets).size()) {
      return true;
    }
    const auto& current = config.barPreview();
    auto name = ipc::nextBarWidgetName(type, [&](const std::string& candidate) {
      return current.widgets.contains(candidate)
          || config::barReferencesWidget(current, candidate)
          || std::ranges::any_of(
                 current.bars,
                 [&](const auto& other) {
                   return std::ranges::any_of(other.monitorOverrides, [&](const auto& monitor) {
                     return monitor.widgets.contains(candidate);
                   });
                 }
          )
          || config.hasOverride({"widget", candidate});
    });
    auto lane = bar.*kLanes[at.lane].widgets;
    lane.insert(lane.begin() + static_cast<std::ptrdiff_t>(at.index), name);
    std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> changes;
    changes.reserve(2);
    changes.emplace_back(lanePath(bar, at.lane), std::move(lane));
    changes.emplace_back(std::vector<std::string>{"widget", name, "type"}, std::move(type));
    return config.stageBarEdits(changes);
  }

  bool removeWidget(ConfigService& config, const BarConfig& bar, shell::reorder::Position at) {
    if (widgetEntry(bar, at).empty()) {
      return true;
    }
    const auto& original = bar.*kLanes[at.lane].widgets;
    const auto item = original.begin() + static_cast<std::ptrdiff_t>(at.index);
    Widgets lane;
    lane.reserve(original.size() - 1);
    lane.insert(lane.end(), original.begin(), item);
    lane.insert(lane.end(), item + 1, original.end());
    std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> changes;
    changes.emplace_back(lanePath(bar, at.lane), std::move(lane));
    return config.stageBarEdits(changes, *item);
  }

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

    std::vector<std::pair<std::vector<std::string>, ConfigOverrideValue>> changes;
    changes.reserve(sameLane ? 1 : 2);
    changes.emplace_back(lanePath(bar, from.lane), std::move(source));
    if (!sameLane) {
      changes.emplace_back(lanePath(bar, to.lane), std::move(destination));
    }
    return config.stageBarEdits(changes);
  }
} // namespace pollen::desktop::bar
