#pragma once

#include <cstddef>
#include <optional>
#include <vector>

// Where toasts go along the vertical axis. Works on plain geometry in the coordinate space of the
// tallest surface that shows the stack.
namespace toast_stack {

  // Rounding slack when comparing edges.
  inline constexpr float kSlack = 0.5F;

  struct Area {
    float bottom = 0.0F; // the area starts at 0
    float gap = 0.0F;    // kept between neighbours
    bool fromBottom = false;
  };

  struct Slot {
    float y = 0.0F;
    float height = 0.0F;

    float bottom() const { return y + height; }
  };

  bool overlaps(const Slot& a, const Slot& b, float gap);

  // Position closest to the anchored edge with room for `height` between the occupied slots.
  std::optional<float> findFreeY(std::vector<Slot> occupied, float height, const Area& area);

  // Distance to move the whole stack so that it ends at the bottom of the area again.
  float shiftToBottom(const std::vector<Slot>& slots, const Area& area);

  struct Toast {
    Slot slot;
    bool pinned = false; // stays where it is, others go around it
  };
  // Closes the gaps between toasts, given oldest first. Returns the new position of each; empty when
  // newer toasts left it no room, which only happens with `newestOnEdge`.
  std::vector<std::optional<float>> collapse(const std::vector<Toast>& toasts, const Area& area, bool newestOnEdge);

  struct Card {
    Slot slot;
    float realHeight = 0.0F;
  };
  // Resting surface position of `cards[target]`, packed from the stacking edge using the real heights the
  // cards have on this surface. Gaps are taken from the shared slots, so hover spacing and dismiss gaps are
  // preserved, but heights are per-monitor real values so cards never overlap or leave height-mismatch gaps.
  float surfaceY(const std::vector<Card>& cards, std::size_t target, const Area& area, float surfaceBottom);

} // namespace toast_stack
