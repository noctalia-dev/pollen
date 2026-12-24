#pragma once

#include "gtk.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop::ipc::gtk {
  // NOLINTBEGIN(modernize-use-constraints)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PointerChanges, theme, size)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Support, gtk3, gtk4)
  // Desktop can still be running without the current theme field during an update (ipc_config_test).
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Catalog, themes, current, writable, changedExternally, failed)
  // NOLINTEND(modernize-use-constraints)
} // namespace pollen::desktop::ipc::gtk
