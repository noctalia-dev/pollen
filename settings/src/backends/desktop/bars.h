#pragma once

#include "backends/desktop/store.h"

namespace pollen::desktop {
  void loadWidgetCatalog(Model& model, const Json& widgets, const Json& plugins = nullptr);
  void loadBars(Model& model, const Store::Snapshot& snapshot);
  Result appendBarEdits(const Model& model, const Store::Snapshot& saved, const Store::Snapshot& current, Json& edits);
} // namespace pollen::desktop
