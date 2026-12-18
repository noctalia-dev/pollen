#pragma once

#include "catalog/catalog.h"

namespace pollen::umbriel {
  std::optional<double> outputScale(std::string_view label);
  bool inherits(const Setting& field, const Value& value);
  int numberScale(const Setting& field);
  std::optional<ConfigValue> configValue(const Setting& field, const Value& value);
  std::optional<Value> displayValue(const Setting& field, const ConfigValue& value);
} // namespace pollen::umbriel
