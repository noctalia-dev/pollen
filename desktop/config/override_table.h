#pragma once

#include "config/config_types.h"
#include "config/toml.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::config {

  // Dotted form of an override path ("bar.main.height"), used as a cache/diagnostic key.
  [[nodiscard]] std::string overridePathKey(const std::vector<std::string>& path);

  // Serializes one override value into `table[key]` using the on-disk TOML shape.
  void insertOverrideValue(toml::table& table, std::string_view key, const ConfigOverrideValue& value);

  DesktopWidgetsConfig readDesktopWidgets(const toml::table& root);
  ControlCenterConfig readControlCenter(const toml::table& root);
  [[nodiscard]] bool applyHomeEdits(
      toml::table& overrides, const ControlCenterConfig& base, const ControlCenterConfig& current,
      const HomeLayoutEdits& edits
  );

  // Patch only edited leaves. A return to the file value removes the corresponding override.
  void applyDesktopWidgetEdits(
      toml::table& overrides, const DesktopWidgetsConfig& base, const DesktopWidgetsConfig& original,
      const DesktopWidgetsConfig& draft
  );

  [[nodiscard]] const toml::node* findOverrideNode(const toml::table& root, const std::vector<std::string>& path);

  // Erases `path` and prunes parent tables left empty, keeping the first `preserveDepth` levels.
  bool eraseOverridePath(toml::table& root, const std::vector<std::string>& path, std::size_t preserveDepth = 0);

} // namespace pollen::desktop::config
