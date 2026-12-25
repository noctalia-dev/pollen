#pragma once

#include "qt.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop::ipc::qt {
  // Older Desktop versions omit the inherited scheme or widget styles (template_refresh_test).
  // NOLINTBEGIN(modernize-use-constraints)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
      Catalog, schemes, current, overridden, failed, changedExternally, widgetStyles, styleOverride
  )
  // NOLINTEND(modernize-use-constraints)
} // namespace pollen::desktop::ipc::qt
