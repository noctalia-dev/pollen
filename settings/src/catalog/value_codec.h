#pragma once

#include "catalog/catalog.h"

namespace pollen {
  std::string choiceToken(std::string_view label);
  // Config value for one of a desktop setting's choice labels.
  std::string desktopToken(const Setting& field, const std::string& value);
  std::optional<int> parseLengthValue(std::string_view spec);
  bool validLength(const Setting& field, std::string_view spec);
  bool inherits(const Setting& field, const Value& value);
  std::optional<ConfigValue> configValue(const Setting& field, const Value& value);
  std::optional<Value> displayValue(const Setting& field, const ConfigValue& value);
} // namespace pollen
