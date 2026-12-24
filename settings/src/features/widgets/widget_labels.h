#pragma once

#include "i18n/i18n.h"
#include "model/model.h"

#include <algorithm>
#include <map>

namespace pollen {
  inline std::string widgetLabel(const Model::WidgetType& widget) {
    return widget.label.empty() || widget.label == widget.type ? i18n::tr("settings.widgets.unknown") : widget.label;
  }

  struct WidgetOption {
    std::string label, icon;
  };

  // Number distinct instances in the visible layout, including members of groups.
  inline auto widgetOptions(const Model& model) {
    std::map<std::string_view, WidgetOption> options;
    std::map<std::string, std::vector<WidgetOption*>> byType;
    const auto add = [&](const std::string& name) {
      auto [it, inserted] = options.try_emplace(name);
      if (inserted) {
        byType[model.widgetType(name)].push_back(&it->second);
      }
    };
    for (const auto& slot : barSlots) {
      for (const auto& name : std::get<StringList>(model.get(slot.id))) {
        if (const auto* group = model.group(name)) {
          for (const auto& member : group->members) {
            add(member);
          }
        } else {
          add(name);
        }
      }
    }
    for (const auto& [type, instances] : byType) {
      const auto it = std::ranges::find(model.widgetTypes, type, &Model::WidgetType::type);
      const bool known = it != model.widgetTypes.end();
      const auto label = known ? widgetLabel(*it) : i18n::tr("settings.widgets.unknown");
      for (std::size_t i = 0; i < instances.size(); ++i) {
        *instances[i] = {
            instances.size() == 1 ? label : label + " " + std::to_string(i + 1), known ? it->icon : "apps"
        };
      }
    }
    return options;
  }
} // namespace pollen
