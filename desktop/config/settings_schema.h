#pragma once

#include <nlohmann/json.hpp>

namespace pollen::desktop::config {

  // Default, limits and accepted values of every config key by dotted path, from the schema that parses them. Settings
  // builds its controls from this. Keys of the unnamed bar are under "bar.". A key without a default is optional.
  [[nodiscard]] nlohmann::json settingsSchemaJson();

} // namespace pollen::desktop::config
