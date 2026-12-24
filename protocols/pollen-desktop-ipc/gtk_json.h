#pragma once

#include "gtk.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop::ipc::gtk {
  // NOLINTBEGIN(modernize-use-constraints)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PointerChanges, theme, size)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Support, gtk3, gtk4)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Catalog, themes, writable, changedExternally, failed)
  // NOLINTEND(modernize-use-constraints)
} // namespace pollen::desktop::ipc::gtk
