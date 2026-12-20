#pragma once

#include "backends/desktop/store.h"

namespace pollen::desktop {
  void loadBars(Model& model, const Store::Snapshot& snapshot);
  Result appendBarEdits(const Model& model, const Store::Snapshot& saved, const Store::Snapshot& current, Json& edits);
} // namespace pollen::desktop
