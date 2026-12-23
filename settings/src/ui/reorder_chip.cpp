#include "ui/controls/drag_source.h"
#include "ui/controls/drop_zone.h"
#include "ui/ui_parts.h"

namespace pollen::parts {
  namespace {
    const char* dragType(const ReorderLane& lane) {
      return lane.kind == ReorderKind::Home ? "home-control" : "bar-widget";
    }
    std::string position(const ReorderLane& lane, std::size_t index) { return lane.key + "|" + std::to_string(index); }
  } // namespace

  std::unique_ptr<DropZone>
  insertionZone(const ReorderLane& lane, std::size_t index, float width, float height, float slop) {
    auto zone = std::make_unique<DropZone>(&lane.controller);
    zone->setValue(position(lane, index));
    zone->setAccepts({dragType(lane)});
    zone->setOnDrop(lane.kind == ReorderKind::Home ? "move-home-control" : "move-widget");
    zone->setEnabled(lane.enabled);
    zone->setSize(width, height);
    zone->setHitSlop(slop);
    zone->setZoneRadius(Style::radiusSm);
    return zone;
  }

  std::unique_ptr<Flex> reorderChip(
      const ReorderLane& lane, std::size_t index, float width, float height, FlexDirection axis, std::string_view glyph,
      std::string_view label, std::string_view tooltip, std::function<void()> onClick,
      std::vector<std::unique_ptr<Button>> actions
  ) {
    const bool horizontal = axis == FlexDirection::Horizontal;
    const float marker = 2 * Style::focusRingWidth;
    auto chunk = row(0);
    chunk->setDirection(axis);
    chunk->setSize(width, height);
    // Ancestor clipping confines each marker's hit area to its own half of this chip.
    auto edge = [&](std::size_t gap) {
      return insertionZone(
          lane, gap, horizontal ? marker : width, horizontal ? height : marker, (horizontal ? width : height) / 2
      );
    };
    chunk->addChild(edge(index));
    auto drag = std::make_unique<DragSource>(&lane.controller);
    drag->setPadding(Style::spaceXs, lane.kind == ReorderKind::Home ? Style::spaceXs : Style::spaceSm);
    const float sourceHeight = lane.kind == ReorderKind::Bar ? Style::controlHeightLg : height;
    drag->setSize(horizontal ? width - 2 * marker : width, horizontal ? sourceHeight : height - 2 * marker);
    drag->setDirection(FlexDirection::Horizontal);
    drag->setAlign(FlexAlign::Center);
    drag->setGap(Style::spaceXs);
    drag->setStyleRadius(Style::radiusLg);
    drag->setDragType(dragType(lane));
    drag->setPayload(position(lane, index));
    drag->setEnabled(lane.enabled);
    drag->setTooltip(tooltip);
    drag->setOnClick(std::move(onClick));
    auto grip = icon("grip-vertical", Style::fontSizeBody, ColorRole::OnSurfaceVariant);
    auto mark = icon(glyph, Style::fontSizeTitle);
    auto caption = text(
        label, Style::fontSizeCaption, ColorRole::OnSurface, FontWeight::Medium, lane.kind == ReorderKind::Home ? 1 : 0
    );
    caption->setFlexGrow(1);
    if (lane.kind == ReorderKind::Home) {
      caption->setEllipsize(TextEllipsize::End);
    }
    const auto paint = [source = drag.get(), grip = grip.get(), mark = mark.get(), caption = caption.get(),
                        enabled = lane.enabled](bool hover) {
      const ItemPart parts[] = {{grip, ColorRole::OnSurfaceVariant}, {mark, ColorRole::Primary}, {caption}};
      applyItemState<Flex>(
          *source, {.hovered = hover, .enabled = enabled}, parts,
          {.restFill = colorSpecFromRole(ColorRole::SurfaceContainer)}
      );
    };
    paint(false);
    drag->inputArea()->setOnEnter([paint](const auto&) { paint(true); });
    drag->inputArea()->setOnLeave([paint] { paint(false); });
    drag->addChild(std::move(grip));
    drag->addChild(std::move(mark));
    drag->addChild(std::move(caption));
    for (auto& action : actions) {
      action->setZIndex(2);
      action->setSize(Style::controlHeightSm, Style::controlHeightSm);
      if (!lane.enabled) {
        action->setEnabled(false);
      }
      action->setOnEnter([paint] { paint(true); });
      action->setOnLeave([paint] { paint(false); });
      drag->addChild(std::move(action));
    }
    chunk->addChild(std::move(drag));
    chunk->addChild(edge(index + 1));
    return chunk;
  }
} // namespace pollen::parts
