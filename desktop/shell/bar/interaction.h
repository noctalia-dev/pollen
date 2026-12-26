#pragma once

#include "render/scene/node.h"
#include "ui/controls/box.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>

namespace bar_interaction {
  struct Span {
    float start;
    float end;
    float size() const { return end - start; }
    Span centeredOn(Span content) const {
      if (start > content.start || end < content.end) {
        return *this;
      }
      const float pad = std::min(content.start - start, end - content.end);
      return {content.start - pad, content.end + pad};
    }
  };

  inline Span bounds(const Node& node, bool vertical) {
    return vertical ? Span{node.y(), node.y() + node.height()} : Span{node.x(), node.x() + node.width()};
  }

  // Slots can touch even when their widgets are far apart. Only visible content divides the gap.
  inline Span occupied(const Node& slot, const Node& section, bool vertical) {
    const auto clip = bounds(slot, vertical);
    const float origin = clip.start + bounds(section, vertical).start;
    Span result{clip.end, clip.start};
    for (const auto& child : section.children()) {
      if (!child->visible() || !child->participatesInLayout()) {
        continue;
      }
      const auto item = bounds(*child, vertical);
      if (item.size() <= 0.F) {
        continue;
      }
      result.start = std::min(result.start, origin + item.start);
      result.end = std::max(result.end, origin + item.end);
    }
    return {std::max(clip.start, result.start), std::min(clip.end, result.end)};
  }

  // Split the actual snapped gap once, including when one neighbor cannot receive input.
  template <class Items, class GetNode, class Visit>
  void partition(const Items& items, bool vertical, Span limits, GetNode nodeFor, Visit visit) {
    auto previous = items.end();
    float start = limits.start;
    for (auto it = items.begin(); it != items.end(); ++it) {
      auto* node = nodeFor(*it);
      if (!node || !node->visible() || !node->participatesInLayout()) {
        continue;
      }
      if (previous != items.end()) {
        auto* prev = nodeFor(*previous);
        if (prev == node) {
          continue;
        }
        const float boundary =
            std::clamp((bounds(*prev, vertical).end + bounds(*node, vertical).start) * 0.5F, start, limits.end);
        visit(*previous, Span{start, boundary});
        start = boundary;
      }
      previous = it;
    }
    if (previous != items.end()) {
      visit(*previous, Span{start, limits.end});
    }
  }

  inline void extend(Node& node, bool vertical, Span target) {
    auto out = node.hitTestOutset();
    const auto content = bounds(node, vertical);
    (vertical ? out.top : out.left) = std::max(0.F, content.start - target.start);
    (vertical ? out.bottom : out.right) = std::max(0.F, target.end - content.end);
    node.setHitTestOutset(out);
  }

  inline void highlight(Box& box, bool vertical, Span main, float center, float cross, float scale) {
    const float length = std::max(0.F, main.size());
    cross = std::min(cross, length);
    const float edge = center - cross * 0.5F;
    box.setPosition(vertical ? edge : main.start, vertical ? main.start : edge);
    box.setSize(vertical ? cross : length, vertical ? length : cross);
    box.setStyleRadius(std::min(Style::radiusMd * scale, cross * 0.25F));
  }

  // Turn the anchor's outer padding into half the gap before the next icon appears.
  inline Span anchorSegment(Span slice, Span content, Span shell, float revealed, bool opensBefore) {
    if (revealed <= 0.F) {
      return shell;
    }
    const float gap = 2.F * (opensBefore ? content.start - slice.start : slice.end - content.end);
    if (revealed < gap) {
      const float closed = shell.size() - revealed;
      if (opensBefore) {
        slice.start = std::lerp(shell.end - closed, slice.start, revealed / gap);
      } else {
        slice.end = std::lerp(shell.start + closed, slice.end, revealed / gap);
      }
    }
    return slice;
  }

  // Slice and parent origin are in shell coordinates, even for nested tray icons.
  inline void highlightSegment(
      Box& box, bool vertical, Span slice, float length, float cross, float radius, float border, float scale,
      float parentMain = 0.F, float parentCross = 0.F
  ) {
    const float inset = std::min(border, cross * 0.5F);
    const float start = std::max(slice.start, inset);
    const float end = std::min(slice.end, length - inset);
    const float extent = std::max(0.F, end - start);
    const float thickness = cross - 2.F * inset;
    const float outer = std::max(0.F, radius - inset);
    const float inner = std::min({outer, Style::scaledRadiusSm(scale), extent * 0.5F});
    // Ease the exposed corners into segment corners as the shell edge moves away.
    const float a = std::max(inner, radius - start);
    const float b = std::max(inner, radius - (length - end));
    const float main = start - parentMain;
    const float edge = inset - parentCross;
    box.setPosition(vertical ? edge : main, vertical ? main : edge);
    box.setSize(vertical ? thickness : extent, vertical ? extent : thickness);
    box.setRadii(vertical ? Radii{a, a, b, b} : Radii{a, b, b, a});
  }

  inline void highlightIcon(Box& box, float iconSize, float padding, float scale) {
    const float pad = std::clamp(padding, 0.F, Style::spaceXs * scale);
    highlight(box, false, {-pad, iconSize + pad}, iconSize * 0.5F, iconSize + 2.F * pad, scale);
  }
} // namespace bar_interaction
