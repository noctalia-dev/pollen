#pragma once

#include "config/config_types.h"
#include "config/toml.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace pollen::desktop::config {

  void seedBuiltinWidgets(Config& config);

  WidgetConfig readWidgetFields(const toml::table& entryTable);
  WidgetConfig resolveBarWidget(const Config& config, const std::string& name, const WidgetConfig* fields);

  std::optional<WidgetSettingValue> readWidgetSettingValue(const toml::node& node);

  // Built-ins store font entries as dotted keys. A plugin can define a string map named font.
  void forEachWidgetSetting(
      const toml::table& table, const std::function<void(std::string key, const toml::node& node)>& visit,
      bool flattenFont = true
  );
  // Writes one setting back, restoring its nested table where applicable.
  void insertWidgetSetting(toml::table& table, std::string_view key, const WidgetSettingValue& value);
  // Writes a value under `key` as is.
  void insertSettingValue(toml::table& table, std::string_view key, const WidgetSettingValue& value);

  // Resolves one `[widget.<name>]` table against the config parsed so far. This
  // is the canonical bar-widget instance resolution used by runtime loading and
  // `config validate`.
  WidgetConfig
  readBarWidgetConfig(std::string_view widgetName, const toml::table& entryTable, const Config& baseConfig);

} // namespace pollen::desktop::config
