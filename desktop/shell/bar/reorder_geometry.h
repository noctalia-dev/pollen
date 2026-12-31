#pragma once

#include "shell/controls/reorder.h"

#include <algorithm>
#include <optional>
#include <vector>

struct BarInstance;

namespace pollen::desktop::bar {
  struct EditTarget {
    shell::reorder::Position insertion;
    std::optional<shell::reorder::Position> item;
  };

  struct ReorderGeometry {
    std::vector<shell::reorder::Item> items;
    std::vector<shell::reorder::Target> targets;

    std::optional<EditTarget> editTarget(float x, float y) const {
      const auto hit = [x, y](LayoutRect r) { return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height; };
      const auto target = std::ranges::find_if(targets, hit, &shell::reorder::Target::hit);
      if (target == targets.end()) {
        return std::nullopt;
      }
      EditTarget result{target->position, std::nullopt};
      const auto item = std::ranges::find_if(items, hit, &shell::reorder::Item::hit);
      if (item != items.end()) {
        result.item = item->position;
      }
      return result;
    }
  };

  void syncWidgetReorder(BarInstance& instance);
} // namespace pollen::desktop::bar
