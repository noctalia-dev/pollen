#pragma once

#include "catalog/catalog.h"

#include <nlohmann/json.hpp>

namespace pollen {
  const nlohmann::json& lookup(const nlohmann::json& document, std::string_view key);
  const nlohmann::json& atPath(const nlohmann::json& document, std::string_view path);
  void patch(nlohmann::json& table, std::string_view path, const nlohmann::json& value);
  nlohmann::json encode(const ConfigValue& value);
} // namespace pollen
