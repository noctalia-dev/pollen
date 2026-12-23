#pragma once

#include "config/config_types.h"
#include "config/toml.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace pollen::desktop::config {

  void seedBuiltinWidgets(Config& config);

  std::optional<WidgetSettingValue> readWidgetSettingValue(const toml::node& node);

  // Settings maps are flat: the entries of a `font` table are stored as "font.<key>".
  void forEachWidgetSetting(
      const toml::table& table, const std::function<void(std::string key, const toml::node& node)>& visit
  );
  // Writes one flat setting back; "font.<key>" lands in the `font` table.
  void insertWidgetSetting(toml::table& table, std::string_view key, const WidgetSettingValue& value);
  // Writes a value under `key` as is.
  void insertSettingValue(toml::table& table, std::string_view key, const WidgetSettingValue& value);

  // Resolves one `[widget.<name>]` table against the config parsed so far. This
  // is the canonical bar-widget instance resolution used by runtime loading and
  // `config validate`.
  WidgetConfig
  readBarWidgetConfig(std::string_view widgetName, const toml::table& entryTable, const Config& baseConfig);

} // namespace pollen::desktop::config
