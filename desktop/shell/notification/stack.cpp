#include "shell/notification/stack.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>

namespace toast_stack {

  namespace {

    // Distance of a slot from the anchored edge; converts back to y with the same formula.
    float edgeDistance(float y, float height, const Area& area) {
      return area.fromBottom ? area.bottom - (y + height) : y;
    }

    float yAtEdgeDistance(float distance, float height, const Area& area) {
      return area.fromBottom ? area.bottom - distance - height : distance;
    }

  } // namespace

  std::optional<float> findFreeY(std::vector<Slot> occupied, float height, const Area& area) {
    if (area.fromBottom) {
      std::ranges::sort(occupied, std::ranges::greater{}, &Slot::bottom);
      float cursorBottom = area.bottom;
      for (const auto& slot : occupied) {
        const float candidateTop = cursorBottom - height;
        if (candidateTop >= slot.bottom() + area.gap - kSlack) {
          return candidateTop;
        }
        cursorBottom = std::min(cursorBottom, slot.y - area.gap);
      }
      const float candidateTop = cursorBottom - height;
      // Never above the area: a negative position means queued to the caller.
      return candidateTop >= -kSlack ? std::optional(std::max(candidateTop, 0.0F)) : std::nullopt;
    }

    std::ranges::sort(occupied, {}, &Slot::y);
    float cursor = 0.0F;
    for (const auto& slot : occupied) {
      if (cursor + height <= slot.y - area.gap + kSlack) {
        return cursor;
      }
      cursor = std::max(cursor, slot.bottom() + area.gap);
    }
    return cursor + height <= area.bottom + kSlack ? std::optional(cursor) : std::nullopt;
  }

  float shiftToBottom(const std::vector<Slot>& slots, const Area& area) {
    if (slots.empty()) {
      return 0.0F;
    }
    const float shift = area.bottom - std::ranges::max(slots, {}, &Slot::bottom).bottom();
    return std::abs(shift) <= kSlack ? 0.0F : shift;
  }

  std::vector<std::optional<float>> collapse(const std::vector<Toast>& toasts, const Area& area) {
    struct ReservedSlot {
      float start;
      float end;
    };
    std::vector<ReservedSlot> reserved;
    for (const auto& toast : toasts) {
      if (toast.pinned) {
        const float start = edgeDistance(toast.slot.y, toast.slot.height, area);
        reserved.push_back({start, start + toast.slot.height});
      }
    }

    std::vector<std::optional<float>> positions(toasts.size());
    float cursor = 0.0F;
    for (std::size_t i = toasts.size(); i-- > 0;) {
      const float height = toasts[i].slot.height;
      if (toasts[i].pinned) {
        positions[i] = std::max(toasts[i].slot.y, 0.0F);
        continue;
      }
      bool shifted = true;
      while (shifted) {
        shifted = false;
        for (const auto& slot : reserved) {
          if (cursor < slot.end + area.gap && cursor + height + area.gap > slot.start) {
            cursor = slot.end + area.gap;
            shifted = true;
          }
        }
      }
      if (cursor + height <= area.bottom + kSlack) {
        positions[i] = std::max(yAtEdgeDistance(cursor, height, area), 0.0F);
      }
      cursor += height + area.gap;
    }
    return positions;
  }

  float surfaceY(const std::vector<Card>& cards, std::size_t target, const Area& area, float surfaceBottom) {
    const auto distance = [&](std::size_t i) { return edgeDistance(cards[i].slot.y, cards[i].slot.height, area); };
    std::vector<std::size_t> order(cards.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::sort(order, {}, distance);

    float cursor = distance(order.front());
    for (std::size_t k = 0; order[k] != target; ++k) {
      // Preserve the gap the shared slots placed after this card (the normal gap, larger
      // when hover or a dismissed-but-not-collapsed slot left extra space), but advance by
      // the real height so the next card sits exactly below/above the previous one.
      const float slotGap = distance(order[k + 1]) - (distance(order[k]) + cards[order[k]].slot.height);
      cursor += cards[order[k]].realHeight + std::max(area.gap, slotGap);
    }
    return area.fromBottom ? surfaceBottom - cursor - cards[target].realHeight : cursor;
  }

} // namespace toast_stack
