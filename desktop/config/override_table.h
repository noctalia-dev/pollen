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

  // On-disk TOML shape of one desktop/lockscreen widget instance.
  [[nodiscard]] toml::table desktopWidgetTable(const DesktopWidgetState& widget);

  [[nodiscard]] const toml::node* findOverrideNode(const toml::table& root, const std::vector<std::string>& path);

  // Erases `path` and prunes parent tables left empty, keeping the first `preserveDepth` levels.
  bool eraseOverridePath(toml::table& root, const std::vector<std::string>& path, std::size_t preserveDepth = 0);

} // namespace pollen::desktop::config
