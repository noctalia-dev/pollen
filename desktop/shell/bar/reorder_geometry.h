#pragma once

#include "shell/controls/reorder.h"

#include <vector>

struct BarInstance;

namespace pollen::desktop::bar {
  struct ReorderGeometry {
    std::vector<shell::reorder::Item> items;
    std::vector<shell::reorder::Target> targets;
  };

  void syncWidgetReorder(BarInstance& instance);
} // namespace pollen::desktop::bar
