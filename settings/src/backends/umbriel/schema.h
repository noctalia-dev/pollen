#pragma once

#include "catalog/catalog.h"

#include <nlohmann/json.hpp>

namespace pollen::umbriel {
  // Gives every Umbriel setting in the catalog the default and limits from Umbriel's `config-schema`. Returns the
  // settings it does not describe, whose choices differ from the ones it accepts, or that would show a value Umbriel
  // does not have without saying so (Setting::whenUnset). Not thread-safe: call it where the model is used.
  StringList applySchema(const nlohmann::json& options);
  bool schemaLoaded();
} // namespace pollen::umbriel
