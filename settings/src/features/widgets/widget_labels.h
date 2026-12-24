#pragma once

#include "i18n/i18n.h"
#include "model/model.h"

#include <algorithm>
#include <map>

namespace pollen {
  inline bool hasOverrides(const BarWidget& widget) {
    return !widget.values.empty() || !widget.actions.empty() || !widget.fileActions.empty();
  }

  inline bool customizedDisplay(const SurfaceProfile& bar, const std::string& scope, std::string_view name = {}) {
    const auto widgets = bar.widgets.find(scope);
    if (!name.empty()) {
      if (widgets == bar.widgets.end()) {
        return false;
      }
      const auto item = widgets->second.find(name);
      return item != widgets->second.end() && hasOverrides(item->second);
    }
    const auto values = bar.overrides.find(scope);
    return (values != bar.overrides.end() && !values->second.empty())
        || bar.groups.contains(scope)
        || (widgets != bar.widgets.end()
            && std::ranges::any_of(widgets->second, [](const auto& item) { return hasOverrides(item.second); }));
  }

  inline std::string displayException(const Model& model, const Setting* field, std::string_view gesture) {
    if (!model.monitorScope().empty()) {
      return {};
    }
    const auto& bar = model.surfaceProfile();
    const std::string* first = nullptr;
    int count = 0;
    for (const auto& [scope, values] : bar.overrides) {
      if (field && field->surface()) {
        if (!values.contains(field->id)) {
          continue;
        }
      } else {
        const auto widgets = bar.widgets.find(scope);
        if (widgets == bar.widgets.end()) {
          continue;
        }
        const auto it = widgets->second.find(model.selectedWidget());
        if (it == widgets->second.end()) {
          continue;
        }
        const auto& widget = it->second;
        const bool custom = field ? widget.values.contains(field->id)
                                  : widget.actions.contains(gesture) || widget.fileActions.contains(gesture);
        if (!custom || !model.canSelectWidgetScope(scope)) {
          continue;
        }
      }
      first = &scope;
      ++count;
    }
    if (!first) {
      return {};
    }
    return count == 1 ? i18n::tr("settings.widgets.customized-on", "name", *first)
                      : i18n::tr("settings.widgets.customized-count", "count", std::to_string(count));
  }

  inline std::string displayException(const Model& model, const Setting& field) {
    return field.surface() || field.widget ? displayException(model, &field, {}) : std::string{};
  }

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
