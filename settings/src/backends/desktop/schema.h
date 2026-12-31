#pragma once

#include "catalog/catalog.h"

#include <expected>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace pollen::desktop {
  // Gives every desktop setting in the catalog the default and limits the desktop published in config-dump. Returns the
  // settings it does not describe, or whose choices differ from the ones it accepts. Not thread-safe: call it where the
  // model is used.
  StringList applySchema(const nlohmann::json& schema);

  // A config node of a scalar desktop setting. No value for null.
  std::expected<std::optional<ConfigValue>, std::string> readValue(const std::string& key, const nlohmann::json& node);
} // namespace pollen::desktop
