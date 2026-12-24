#pragma once

#include "config/config_types.h"
#include "pollen-desktop-ipc/bar.h"

#include <algorithm>
#include <string>
#include <vector>

namespace pollen::desktop::bar {

  template <typename Predicate> bool anyWidget(const BarConfig& bar, Predicate matches) {
    for (const auto* lane : {&bar.startWidgets, &bar.centerWidgets, &bar.endWidgets}) {
      for (const auto& entry : *lane) {
        if (!isGroupToken(entry)) {
          if (matches(entry)) {
            return true;
          }
        } else if (
            const auto* group = findBarGroup(bar, groupTokenId(entry));
            group && group->enabled && std::ranges::any_of(group->members, matches)
        ) {
          return true;
        }
      }
    }
    return false;
  }

  inline bool opensMonitorSettings(const BarConfig& base, const BarMonitorOverride& monitor, const std::string& name) {
    return monitor.widgets.contains(name)
        || !anyWidget(base, [&](const std::string& member) { return member == name; });
  }

  // Pin actions edit the list the widget is displaying, not an unrelated local style override.
  inline std::vector<std::string>
  widgetSettingPath(const BarConfig& bar, const std::string& name, const std::string& field) {
    const auto local = bar.widgetOverrides.find(name);
    if (local != bar.widgetOverrides.end() && local->second.hasSetting(field)) {
      return {"bar", bar.name, "monitor", bar.monitorName, ipc::kMonitorWidget, name, field};
    }
    return {"widget", name, field};
  }

} // namespace pollen::desktop::bar
