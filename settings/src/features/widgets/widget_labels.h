#pragma once

#include "i18n/i18n.h"
#include "model/model.h"
#include "util/string_utils.h"

#include <algorithm>
#include <format>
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
        || (bar.emptySpace.contains(scope) && hasOverrides(bar.emptySpace.at(scope)))
        || (widgets != bar.widgets.end()
            && std::ranges::any_of(widgets->second, [](const auto& item) { return hasOverrides(item.second); }));
  }

  inline std::string displayException(
      const Model& model, const Setting* field, std::string_view gesture, ActionTarget target = ActionTarget::Widget
  ) {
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
      } else if (target == ActionTarget::EmptySpace) {
        const auto space = bar.emptySpace.find(scope);
        if (space == bar.emptySpace.end()
            || (!space->second.actions.contains(gesture) && !space->second.fileActions.contains(gesture))) {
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
    return field.surface() || field.storage == Storage::Widget ? displayException(model, &field, {}) : std::string{};
  }

  inline std::string widgetLabel(const Model::WidgetType& widget) {
    return widget.label.empty() || widget.label == widget.type ? i18n::tr("settings.widgets.unknown") : widget.label;
  }

  struct PickerOption {
    std::string value, label, icon, choice;
  };

  inline std::vector<PickerOption>
  matchingPickerOptions(const Model& model, std::string_view target, std::string_view search) {
    const auto query = StringUtils::normalizeForSearch(search);
    std::vector<PickerOption> options;
    const auto matches = [&](std::string_view text) { return StringUtils::normalizeForSearch(text).contains(query); };
    if (Model::isHomeColumn(target)) {
      for (const auto& entry : model.homeControls) {
        if (model.canAddHomeControl(entry)) {
          const auto kind = i18n::tr(entry.tile ? "settings.control-center.tile" : "settings.control-center.card");
          auto label = entry.label + " · " + kind;
          if (query.empty() || matches(label) || matches(entry.id)) {
            options.push_back({entry.id, std::move(label), entry.icon});
          }
        }
      }
    } else {
      options.reserve(model.widgetTypes.size());
      for (const auto& widget : model.widgetTypes) {
        const auto label = widgetLabel(widget);
        if (query.empty() || matches(label) || matches(widget.type)) {
          options.push_back({widget.type, label, widget.icon});
        }
        if (query.empty() || widget.detailId.empty()) {
          continue;
        }
        const auto& field = setting(widget.detailId);
        if (field.widget->dynamicChoices) {
          continue;
        }
        for (std::size_t i = 0; i < field.choices.size(); ++i) {
          const auto& detail = field.widget->labels[i];
          if (matches(detail) || matches(field.choices[i])) {
            options.push_back({widget.type, std::format("{} · {}", label, detail), widget.icon, field.choices[i]});
          }
        }
      }
    }
    std::ranges::sort(options, {}, &PickerOption::label);
    return options;
  }

  struct WidgetOption {
    std::string label, icon;
  };

  // Number distinct instances in the visible layout, including members of groups.
  inline auto widgetOptions(const Model& model) {
    std::map<std::string_view, WidgetOption> options;
    std::map<std::string, std::vector<WidgetOption*>> byLabel;
    const auto add = [&](const std::string& name) {
      auto [it, inserted] = options.try_emplace(name);
      if (!inserted) {
        return;
      }
      const auto type = std::ranges::find(model.widgetTypes, model.widgetType(name), &Model::WidgetType::type);
      auto& option = it->second;
      if (type == model.widgetTypes.end()) {
        option = {i18n::tr("settings.widgets.unknown"), "apps"};
      } else {
        option = {widgetLabel(*type), type->icon};
        if (!type->detailId.empty()) {
          const auto& field = setting(type->detailId);
          const auto* value = model.widgetOverride(name, field.id, false);
          const auto& detail = std::get<std::string>(value ? *value : field.initial);
          if (!detail.empty() && !(field.widget->dynamicChoices && field.initial == Value{detail})) {
            const auto choice = std::ranges::find(field.choices, detail);
            option.label += " · "
                + (choice == field.choices.end()
                       ? detail
                       : field.widget->labels[static_cast<std::size_t>(choice - field.choices.begin())]);
          }
        }
      }
      byLabel[option.label].push_back(&option);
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
    for (const auto& [label, instances] : byLabel) {
      if (instances.size() > 1) {
        for (std::size_t i = 0; i < instances.size(); ++i) {
          instances[i]->label = label + " " + std::to_string(i + 1);
        }
      }
    }
    return options;
  }
} // namespace pollen
