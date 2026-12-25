#pragma once

#include "config/config_types.h"
#include "config/widget_settings_registry.h"

#include <string>
#include <string_view>
#include <vector>

namespace scripting {
  class PluginRegistry;
}

namespace desktop_settings {

  struct DesktopWidgetTypeSpec {
    std::string_view type;
    std::string_view labelKey;
  };

  // One pickable widget type for the editor: built-in types (label translated)
  // plus every plugin [[desktop_widget]] entry (value = "author/plugin:entry").
  struct DesktopWidgetTypeOption {
    std::string value;
    std::string label;
  };

  const std::vector<DesktopWidgetTypeSpec>& desktopWidgetTypeSpecs();
  std::vector<DesktopWidgetTypeOption> desktopWidgetTypeOptions();
  std::string desktopWidgetTypeLabel(std::string_view type);
  std::vector<settings::WidgetSettingSpec> desktopWidgetSettingSpecs(std::string_view type);
  std::vector<settings::WidgetSettingSpec> commonDesktopWidgetSettingSpecs(std::string_view type = {});
  // Schema projection (per-type + common settings), consumed by `config validate`.
  pollen::desktop::config::schema::WidgetSettingSchema
  desktopWidgetSettingSchema(std::string_view type, scripting::PluginRegistry* pluginRegistry = nullptr);
  // A setting the widget doesn't store follows its default. `file` is the widget as the config files define it, or
  // null; its values take the place of the defaults.
  bool desktopWidgetSettingsChanged(const DesktopWidgetState& widget, const DesktopWidgetState* file);
  void setDesktopWidgetSetting(
      DesktopWidgetState& widget, const DesktopWidgetState* file, const std::string& key, WidgetSettingValue value
  );
  void resetDesktopWidgetSettings(DesktopWidgetState& widget, const DesktopWidgetState* file);

} // namespace desktop_settings
