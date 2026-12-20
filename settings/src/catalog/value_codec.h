#pragma once

#include "catalog/catalog.h"

namespace pollen {
  std::string choiceToken(std::string_view label);
  std::optional<int> parseLengthValue(std::string_view spec);
  std::optional<double> outputScale(std::string_view label);
  bool inherits(const Setting& field, const Value& value);
  std::optional<ConfigValue> configValue(const Setting& field, const Value& value);
  std::optional<Value> displayValue(const Setting& field, const ConfigValue& value);
} // namespace pollen
