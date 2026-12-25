#include "config/config_export.h"

#include "config/output_config_resolve.h"
#include "config/schema/config_schema.h"
#include "config/schema/config_sections.h"
#include "config/schema/engine.h"
#include "config/widget_config.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace config_export {
  namespace schema = pollen::desktop::config::schema;

  namespace {

    toml::table widgetConfigTable(const WidgetConfig& widget) {
      toml::table table;
      if (!widget.type.empty()) {
        table.insert_or_assign("type", widget.type);
      }

      std::vector<std::string> keys;
      keys.reserve(widget.settings.size());
      for (const auto& [key, value] : widget.settings) {
        (void)value;
        keys.push_back(key);
      }
      std::ranges::sort(keys);

      for (const auto& key : keys) {
        pollen::desktop::config::insertWidgetSetting(table, key, widget.settings.at(key));
      }
      std::vector<std::string> tableKeys;
      tableKeys.reserve(widget.tables.size());
      for (const auto& [key, map] : widget.tables) {
        (void)map;
        tableKeys.push_back(key);
      }
      std::ranges::sort(tableKeys);
      for (const auto& key : tableKeys) {
        const auto& map = widget.tables.at(key);
        toml::table subtable;
        std::vector<std::string> mapKeys;
        mapKeys.reserve(map.size());
        for (const auto& [mapKey, value] : map) {
          (void)value;
          mapKeys.push_back(mapKey);
        }
        std::ranges::sort(mapKeys);
        for (const auto& mapKey : mapKeys) {
          const auto& value = map.at(mapKey);
          subtable.insert_or_assign(mapKey, value);
        }
        table.insert_or_assign(key, std::move(subtable));
      }
      return table;
    }

    // [plugin_settings."author/plugin"] — the per-plugin override maps, keyed by plugin
    // id. Open-ended (validated against each plugin's manifest), so it is emitted from
    // the parsed values rather than a schema.
    toml::table pluginSettingsTable(const PluginsConfig& plugins) {
      toml::table table;
      std::vector<std::string> pluginIds;
      pluginIds.reserve(plugins.pluginSettings.size());
      for (const auto& [pluginId, settings] : plugins.pluginSettings) {
        (void)settings;
        pluginIds.push_back(pluginId);
      }
      std::ranges::sort(pluginIds);

      for (const auto& pluginId : pluginIds) {
        const auto& settings = plugins.pluginSettings.at(pluginId);
        toml::table perPlugin;
        std::vector<std::string> keys;
        keys.reserve(settings.size());
        for (const auto& [key, value] : settings) {
          (void)value;
          keys.push_back(key);
        }
        std::ranges::sort(keys);
        for (const auto& key : keys) {
          pollen::desktop::config::insertSettingValue(perPlugin, key, settings.at(key));
        }
        table.insert_or_assign(pluginId, std::move(perPlugin));
      }
      return table;
    }

    // Base bar always emits position; the concrete fields come from the schema.
    // Each monitor override is resolved against the base and flattened through the
    // same schema, with match + (optional) position written explicitly — the
    // override's own optional fields are never serialized directly.
    toml::table barConfigTable(const BarConfig& bar) {
      toml::table table = schema::writeTable(bar, schema::barFieldsSchema());
      table.insert_or_assign("position", bar.position);

      if (!bar.monitorOverrides.empty()) {
        toml::table monitors;
        for (const auto& ovr : bar.monitorOverrides) {
          if (ovr.match.empty()) {
            continue;
          }
          BarConfig resolved = bar;
          pollen::desktop::config::applyBarMonitorOverride(resolved, ovr);
          toml::table monitor = schema::writeTable(resolved, schema::barFieldsSchema());
          monitor.insert_or_assign("match", ovr.match);
          if (!ovr.widgets.empty()) {
            toml::table widgets;
            for (const auto& [name, widget] : ovr.widgets) {
              widgets.insert_or_assign(name, widgetConfigTable(widget));
            }
            monitor.insert_or_assign(pollen::desktop::ipc::kMonitorWidget, std::move(widgets));
          }
          if (ovr.position) {
            monitor.insert_or_assign("position", *ovr.position);
          }
          monitors.insert_or_assign(ovr.match, std::move(monitor));
        }
        table.insert_or_assign("monitor", std::move(monitors));
      }
      return table;
    }

  } // namespace

  toml::table serializeBars(const Config& config) {
    toml::table root;

    toml::table barRoot;
    toml::array barOrder;
    for (const auto& bar : config.bars) {
      if (bar.name.empty()) {
        continue;
      }
      barOrder.push_back(bar.name);
      barRoot.insert_or_assign(bar.name, barConfigTable(bar));
    }
    barRoot.insert_or_assign("order", std::move(barOrder));
    root.insert_or_assign("bar", std::move(barRoot));

    toml::table widgetRoot;
    std::vector<std::string> widgetNames;
    widgetNames.reserve(config.widgets.size());
    for (const auto& [name, widget] : config.widgets) {
      (void)widget;
      widgetNames.push_back(name);
    }
    std::ranges::sort(widgetNames);
    for (const auto& name : widgetNames) {
      widgetRoot.insert_or_assign(name, widgetConfigTable(config.widgets.at(name)));
    }
    root.insert_or_assign("widget", std::move(widgetRoot));
    return root;
  }

  toml::table serialize(const Config& config) {
    auto root = serializeBars(config);
    for (const schema::SectionSpec& spec : schema::sections()) {
      root.insert_or_assign(spec.name, spec.write(config));
    }
    root.insert_or_assign("plugin_settings", pluginSettingsTable(config.plugins));

    return root;
  }

} // namespace config_export
