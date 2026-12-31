#include "shell/bar/reorder_geometry.h"

#include "shell/bar/bar_instance.h"
#include "shell/bar/interaction.h"
#include "ui/style.h"

#include <algorithm>
#include <array>

namespace pollen::desktop::bar {
  namespace {
    using bar_interaction::Span;

    struct LaneSpan {
      Span occupied{};
      bool collapsed = false;
    };

    Span intersect(Span a, Span b) { return {std::max(a.start, b.start), std::min(a.end, b.end)}; }

    float boundary(const LaneSpan& left, const LaneSpan& right) {
      if (left.collapsed != right.collapsed) {
        return left.collapsed ? left.occupied.end : right.occupied.start;
      }
      return (left.occupied.end + right.occupied.start) * 0.5F;
    }
  } // namespace

  void syncWidgetReorder(BarInstance& instance) {
    auto& [items, targets] = instance.reorderGeometry;
    items.clear();
    targets.clear();
    const auto& body = *instance.contentClip;
    if (!body.visible()) {
      instance.reorder->sync({}, {});
      return;
    }

    const auto& cfg = instance.barConfig;
    const bool vertical = cfg.position == "left" || cfg.position == "right";
    const std::array sizes{cfg.startWidgets.size(), cfg.centerWidgets.size(), cfg.endWidgets.size()};
    float x, y;
    Node::absolutePosition(&body, x, y);
    const float origin = vertical ? y : x;
    const float edge = vertical ? x : y;
    const Span main{origin, origin + bar_interaction::bounds(body, vertical).size()};
    const Span cross{edge, edge + bar_interaction::bounds(body, !vertical).size()};
    auto rect = [&](Span axis, Span band) {
      return vertical ? LayoutRect{band.start, axis.start, band.size(), axis.size()}
                      : LayoutRect{axis.start, band.start, axis.size(), band.size()};
    };
    auto axisOf = [&](LayoutRect r) { return vertical ? Span{r.y, r.y + r.height} : Span{r.x, r.x + r.width}; };
    const float thickness = std::min(main.size(), 2.F * Style::focusRingWidth);
    auto line = [&](float at) {
      const float start = std::clamp(at - thickness * 0.5F, main.start, main.end - thickness);
      return rect({start, start + thickness}, cross);
    };

    std::array<LaneSpan, 3> lanes{};
    for (std::size_t i = 0; i < lanes.size(); ++i) {
      const auto& lane = instance.lanes[i];
      auto& [occupied, collapsed] = lanes[i];
      auto slot = bar_interaction::bounds(*lane.slot, vertical);
      slot = intersect({origin + slot.start, origin + slot.end}, main);
      auto band = bar_interaction::bounds(*lane.slot, !vertical);
      band = intersect({edge + band.start, edge + band.end}, cross);
      const auto first = items.size();
      for (const auto& widget : lane.widgets) {
        const auto index = widget->laneIndex();
        auto* node = widget->layoutBoundsNode();
        if (!index
            || !node
            || !node->visible()
            || !node->participatesInLayout()
            || (items.size() > first && items.back().content == node)) {
          continue;
        }
        Node::absolutePosition(node, x, y);
        const float at = vertical ? y : x;
        const float across = vertical ? x : y;
        const auto hit = intersect(slot, {at, at + bar_interaction::bounds(*node, vertical).size()});
        if (hit.size() <= 0.F
            || intersect(band, {across, across + bar_interaction::bounds(*node, !vertical).size()}).size() <= 0.F) {
          continue;
        }
        items.push_back({{i, *index}, rect(hit, cross), node});
      }
      if (items.size() > first) {
        occupied = {axisOf(items[first].hit).start, axisOf(items.back().hit).end};
      } else {
        collapsed = slot.size() <= 0.F;
        const float size = static_cast<float>(cfg.thickness);
        const float extent = collapsed ? std::min(size, main.size()) * 0.5F : std::min(size, slot.size());
        const float alignment = static_cast<float>(i) * 0.5F;
        const float start = collapsed ? std::clamp(slot.start - extent * alignment, main.start, main.end - extent)
                                      : slot.start + (slot.size() - extent) * alignment;
        occupied = {start, start + extent};
      }
    }

    std::size_t next = 0;
    float cursor = main.start;
    for (std::size_t i = 0; i < lanes.size(); ++i) {
      const float end =
          i + 1 == lanes.size() ? main.end : std::clamp(boundary(lanes[i], lanes[i + 1]), cursor, main.end);
      const Span occupied = lanes[i].occupied;
      if (next == items.size() || items[next].position.lane != i) {
        const float inset = std::min(Style::spaceXs * cfg.scale, 0.25F * std::min(occupied.size(), cross.size()));
        const auto hint =
            rect({occupied.start + inset, occupied.end - inset}, {cross.start + inset, cross.end - inset});
        targets.push_back(
            {{i, sizes[i]}, rect({cursor, end}, cross), line((occupied.start + occupied.end) * 0.5F), hint}
        );
      } else {
        float previous = occupied.start;
        while (next < items.size() && items[next].position.lane == i) {
          const auto first = next++;
          const auto position = items[first].position;
          // One configured group may have separate shells. Include the gaps between its pieces.
          while (next < items.size() && items[next].position == position) {
            ++next;
          }
          const Span entry{axisOf(items[first].hit).start, axisOf(items[next - 1].hit).end};
          if (next > first + 1) {
            for (auto piece = first; piece < next; ++piece) {
              items[piece].hit = rect(entry, cross);
            }
          }
          const float mid = std::clamp((entry.start + entry.end) * 0.5F, cursor, end);
          if (mid > cursor) {
            targets.push_back({position, rect({cursor, mid}, cross), line((previous + entry.start) * 0.5F)});
          }
          cursor = mid;
          previous = entry.end;
        }
        if (cursor < end) {
          targets.push_back({{i, items[next - 1].position.index + 1}, rect({cursor, end}, cross), line(previous)});
        }
      }
      cursor = end;
    }
    instance.reorder->sync(items, targets);
  }
} // namespace pollen::desktop::bar
