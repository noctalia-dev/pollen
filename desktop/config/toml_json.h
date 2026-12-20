#pragma once

#include "config/toml.h"

#include <cstddef>
#include <expected>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::config {

  // TOML <-> JSON bridging for the config IPC (`config-dump`, `config-overrides`).
  [[nodiscard]] nlohmann::json tomlNodeToJson(const toml::node& node);
  [[nodiscard]] nlohmann::json tomlTableToJson(const toml::table& table);

  // Splits a dotted config key ("bar.main.height") into path parts, rejecting empty segments.
  [[nodiscard]] std::expected<std::vector<std::string>, std::string> splitConfigPath(std::string_view key);

  // Writes `value` at dotted `key`, creating intermediate tables.
  std::expected<void, std::string> setTomlDotted(toml::table& root, std::string_view key, const nlohmann::json& value);

  // Removes the value at `parts[index..]` and prunes tables left empty.
  void unsetTomlDotted(toml::table& table, const std::vector<std::string>& parts, std::size_t index = 0);

} // namespace pollen::desktop::config
