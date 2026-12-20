#pragma once

#include "catalog/catalog.h"

#include <nlohmann/json_fwd.hpp>

namespace pollen::desktop {
  std::optional<Value> decodeBarValue(const Setting& field, const nlohmann::json& node);
  nlohmann::json encodeBarValue(const Setting& field, const Value& value);
} // namespace pollen::desktop
