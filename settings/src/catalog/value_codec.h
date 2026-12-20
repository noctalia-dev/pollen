#pragma once

#include "catalog/catalog.h"

namespace pollen {
  std::optional<double> outputScale(std::string_view label);
  bool inherits(const Setting& field, const Value& value);
  std::optional<ConfigValue> configValue(const Setting& field, const Value& value);
  std::optional<Value> displayValue(const Setting& field, const ConfigValue& value);
} // namespace pollen
