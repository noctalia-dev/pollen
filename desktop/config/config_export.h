#pragma once

#include "config/config_types.h"
#include "config/toml.h"

namespace config_export {

  toml::table serializeBars(const Config& config);
  toml::table serialize(const Config& config);

} // namespace config_export
