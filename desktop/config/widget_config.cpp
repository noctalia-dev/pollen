#include "config/widget_config.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace pollen::desktop::config {

  bool barReferencesWidget(const Config& config, std::string_view name) {
    const auto inGroups = [&](const auto& groups) {
      return std::ranges::any_of(groups, [&](const BarGroup& group) {
        return std::ranges::contains(group.members, name);
      });
    };
    for (const auto& bar : config.bars) {
      if (std::ranges::contains(bar.startWidgets, name)
          || std::ranges::contains(bar.centerWidgets, name)
          || std::ranges::contains(bar.endWidgets, name)
          || inGroups(bar.groups)) {
        return true;
      }
      for (const auto& monitor : bar.monitorOverrides) {
        if ((monitor.startWidgets && std::ranges::contains(*monitor.startWidgets, name))
            || (monitor.centerWidgets && std::ranges::contains(*monitor.centerWidgets, name))
            || (monitor.endWidgets && std::ranges::contains(*monitor.endWidgets, name))
            || (monitor.groups && inGroups(*monitor.groups))) {
          return true;
        }
      }
    }
    return false;
  }

  std::vector<std::string>
  retireBarGroup(toml::table& next, BarConfig& edited, const BarConfig* base, const std::string& id) {
    namespace wire = ipc::group;
    std::vector<std::string> members;
    auto scope = next["bar"][edited.name];
    const auto retire = [&](toml::array* rows, std::vector<BarGroup>& groups, const std::vector<BarGroup>* file) {
      if (!rows || (file && std::ranges::contains(*file, id, &BarGroup::id))) {
        return;
      }
      const auto group = std::ranges::find(groups, id, &BarGroup::id);
      const auto row = std::ranges::find_if(*rows, [&](const toml::node& node) {
        const auto* table = node.as_table();
        return table && (*table)[wire::id].value<std::string_view>() == id;
      });
      if (group != groups.end() && row != rows->end()) {
        // GCC 14 has no std::vector::append_range.
        members.insert(
            members.end(), std::make_move_iterator(group->members.begin()),
            std::make_move_iterator(group->members.end())
        );
        groups.erase(group);
        rows->erase(row);
      }
    };
    // A monitor can own its placements but still use the shared group (bar_config_test).
    if (!groupRefsForBarScope(edited).contains(id)) {
      retire(scope[wire::groups].as_array(), edited.groups, base ? &base->groups : nullptr);
    }
    for (auto& monitor : edited.monitorOverrides) {
      if (!monitor.groups || groupRefsForMonitorScope(edited, monitor).contains(id)) {
        continue;
      }
      const auto* file = base ? &base->groups : nullptr;
      if (base) {
        const auto it = std::ranges::find(base->monitorOverrides, monitor.name, &BarMonitorOverride::name);
        if (it != base->monitorOverrides.end() && it->groups) {
          file = &*it->groups;
        }
      }
      retire(scope["monitor"][monitor.name][wire::groups].as_array(), *monitor.groups, file);
    }
    return members;
  }

  std::optional<WidgetSettingValue> readWidgetSettingValue(const toml::node& node) {
    if (const auto* stringValue = node.as_string()) {
      return WidgetSettingValue{stringValue->get()};
    }
    if (const auto* intValue = node.as_integer()) {
      return WidgetSettingValue{intValue->get()};
    }
    if (const auto* floatValue = node.as_floating_point()) {
      return WidgetSettingValue{floatValue->get()};
    }
    if (const auto* boolValue = node.as_boolean()) {
      return WidgetSettingValue{boolValue->get()};
    }
    if (const auto* arrayValue = node.as_array()) {
      std::vector<std::string> strings;
      for (const auto& item : *arrayValue) {
        if (auto value = item.value<std::string>()) {
          strings.push_back(*value);
        }
      }
      // GCC 16+: -Wfree-nonheap-object false positive on variant move-return.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wfree-nonheap-object"
      return WidgetSettingValue{std::move(strings)};
#pragma GCC diagnostic pop
    }
    if (const auto* tableValue = node.as_table()) {
      WidgetSettingStringMap strings;
      for (const auto& [key, valueNode] : *tableValue) {
        const auto value = valueNode.value<std::string>();
        if (!value.has_value()) {
          return std::nullopt;
        }
        strings.emplace(std::string(key.str()), *value);
      }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wfree-nonheap-object"
      return WidgetSettingValue{std::move(strings)};
#pragma GCC diagnostic pop
    }
    return std::nullopt;
  }

  void forEachWidgetSetting(
      const toml::table& table, const std::function<void(std::string key, const toml::node& node)>& visit,
      bool flattenFont
  ) {
    for (const auto& [key, node] : table) {
      if (const auto* nested = flattenFont && key.str() == "font" ? node.as_table() : nullptr) {
        for (const auto& [child, value] : *nested) {
          visit("font." + std::string(child.str()), value);
        }
      } else {
        visit(std::string(key.str()), node);
      }
    }
  }

  void insertSettingValue(toml::table& table, std::string_view key, const WidgetSettingValue& value) {
    std::visit(
        [&](const auto& concrete) {
          using T = std::decay_t<decltype(concrete)>;
          if constexpr (std::is_same_v<T, std::vector<std::string>>) {
            toml::array array;
            for (const auto& item : concrete) {
              array.push_back(item);
            }
            table.insert_or_assign(key, std::move(array));
          } else if constexpr (std::is_same_v<T, WidgetSettingStringMap>) {
            toml::table map;
            for (const auto& [mapKey, mapValue] : concrete) {
              map.insert_or_assign(mapKey, mapValue);
            }
            table.insert_or_assign(key, std::move(map));
          } else {
            table.insert_or_assign(key, concrete);
          }
        },
        value
    );
  }

  void insertWidgetSetting(toml::table& table, std::string_view key, const WidgetSettingValue& value) {
    if (key.starts_with("font.")) {
      insertSettingValue(*ensureTable(table, "font"), key.substr(5), value);
    } else {
      insertSettingValue(table, key, value);
    }
  }

  WidgetConfig resolveBarWidget(const Config& config, const std::string& name, const WidgetConfig* fields) {
    WidgetConfig result;
    if (const auto it = config.widgets.find(name); it != config.widgets.end()) {
      result = it->second;
    } else {
      result.type = name;
    }
    if (fields) {
      for (const auto& [key, value] : fields->settings) {
        result.settings.insert_or_assign(key, value);
      }
      for (const auto& [key, table] : fields->tables) {
        auto& target = result.tables[key];
        for (const auto& [entry, value] : table) {
          target.insert_or_assign(entry, value);
        }
      }
    }
    return result;
  }

  WidgetConfig resolveBarWidget(const Config& config, const BarConfig& bar, const std::string& name) {
    const auto it = bar.widgetOverrides.find(name);
    return resolveBarWidget(config, name, it == bar.widgetOverrides.end() ? nullptr : &it->second);
  }

  WidgetConfig readWidgetFields(const toml::table& entryTable) {
    WidgetConfig wc;
    forEachWidgetSetting(entryTable, [&wc](std::string key, const toml::node& value) {
      if (key == "type") {
        return;
      }
      if (const auto* tableValue = value.as_table()) {
        std::unordered_map<std::string, std::string> table;
        for (const auto& [tableKey, tableNode] : *tableValue) {
          if (auto parsed = tableNode.value<std::string>()) {
            table.emplace(std::string(tableKey.str()), *parsed);
          }
        }
        wc.tables[std::move(key)] = std::move(table);
      } else if (auto parsed = readWidgetSettingValue(value); parsed.has_value()) {
        wc.settings[std::move(key)] = std::move(*parsed);
      }
    });

    return wc;
  }

  WidgetConfig readBarWidgetConfig(std::string_view widgetName, const toml::table& entryTable) {
    auto wc = readWidgetFields(entryTable);
    wc.type = entryTable["type"].value_or(widgetName);
    return wc;
  }

} // namespace pollen::desktop::config
