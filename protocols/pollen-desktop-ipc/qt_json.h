#pragma once

#include "qt.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop::ipc::qt {
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Catalog, schemes, overridden, failed) // NOLINT(modernize-use-constraints)
} // namespace pollen::desktop::ipc::qt
