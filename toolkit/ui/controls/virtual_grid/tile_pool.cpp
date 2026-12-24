#include "ui/controls/virtual_grid/tile_pool.h"

#include "render/scene/input_area.h"
#include "ui/controls/virtual_grid_view.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

VirtualGridTilePool::VirtualGridTilePool(Node& canvas, InputArea& inputArea, Callbacks callbacks)
    : m_canvas(canvas), m_inputArea(inputArea), m_callbacks(std::move(callbacks)) {}

void VirtualGridTilePool::setAdapter(VirtualGridAdapter* adapter) {
  VirtualGridAdapter* previous = std::exchange(m_adapter, adapter);
  for (const Slot& slot : m_slots) {
    previous->setTileVisible(*slot.tile, false);
    previous->destroyTile(*slot.tile);
    m_canvas.removeChild(slot.tile);
  }
  for (const Slot& slot : m_slots) {
    m_inputArea.removeChild(slot.tooltipArea);
  }
  m_slots.clear();
}

void VirtualGridTilePool::setCursorShape(std::uint32_t shape) {
  if (m_cursorShape == shape) {
    return;
  }
  m_cursorShape = shape;
  for (const Slot& slot : m_slots) {
    slot.tooltipArea->setCursorShape(shape);
  }
}

void VirtualGridTilePool::grow(std::size_t count) {
  while (m_slots.size() < count) {
    const std::size_t slotIndex = m_slots.size();
    auto tile = m_adapter->createTile();
    if (tile == nullptr) {
      return;
    }
    tile->setVisible(false);
    tile->setParticipatesInLayout(false);

    auto tooltipArea = std::make_unique<InputArea>();
    tooltipArea->setVisible(false);
    tooltipArea->setAcceptedButtons(0);
    tooltipArea->setCursorShape(m_cursorShape);
    const auto onMotion = [this, slotIndex](const InputArea::PointerData& data) {
      if (const auto index = m_slots[slotIndex].index) {
        m_callbacks.onMotion(*index, data.localX, data.localY);
      }
    };
    tooltipArea->setOnEnter(onMotion);
    tooltipArea->setOnMotion(onMotion);
    tooltipArea->setOnLeave([this, slotIndex] { m_callbacks.onLeave(m_slots[slotIndex].index); });
    tooltipArea->setTooltipProvider([this, slotIndex] -> TooltipContent {
      const Slot& slot = m_slots[slotIndex];
      if (m_tooltipsSuppressed || !slot.index.has_value()) {
        return {};
      }
      std::string tooltip = slot.overlayHovered ? m_adapter->overlayTooltip(*slot.index) : std::string{};
      if (tooltip.empty()) {
        tooltip = m_adapter->itemTooltip(*slot.index);
      }
      return tooltip.empty() ? TooltipContent{} : TooltipContent{std::move(tooltip)};
    });

    m_slots.push_back({
        .tile = m_canvas.addChild(std::move(tile)),
        .tooltipArea = static_cast<InputArea*>(m_inputArea.addChild(std::move(tooltipArea))),
    });
  }
}

void VirtualGridTilePool::place(std::size_t slotIndex, const Cell& cell, Renderer& renderer) {
  Slot& slot = m_slots[slotIndex];
  slot.placed = true;

  slot.tile->setPosition(cell.rect.x, cell.rect.y);
  slot.tile->setSize(cell.rect.width, cell.rect.height);
  m_adapter->setTileVisible(*slot.tile, cell.visible);

  slot.tooltipArea->setPosition(cell.rect.x, cell.rect.y);
  slot.tooltipArea->setFrameSize(cell.rect.width, cell.rect.height);
  slot.tooltipArea->setVisible(true);
  updateTooltipAnchor(slot, cell.index, cell.overlayHovered);

  if (slot.index != cell.index || slot.state != cell.state) {
    m_adapter->bindTile(*slot.tile, cell.index, cell.state);
    slot.index = cell.index;
    slot.state = cell.state;
  }
  if (slot.overlayHovered != cell.overlayHovered) {
    m_adapter->applyOverlayHover(*slot.tile, cell.overlayHovered);
    slot.overlayHovered = cell.overlayHovered;
  }
  slot.tile->setVisible(true);
  // The canvas does not lay out its children, so without this the glyphs and labels inside are never measured.
  slot.tile->layout(renderer);
}

void VirtualGridTilePool::retireUnplaced(Renderer& renderer) {
  for (Slot& slot : m_slots) {
    if (std::exchange(slot.placed, false)) {
      continue;
    }
    if (slot.tile->visible()) {
      m_adapter->setTileVisible(*slot.tile, false);
      if (slot.overlayHovered) {
        m_adapter->applyOverlayHover(*slot.tile, false);
      }
      m_adapter->releaseTile(*slot.tile, renderer);
    }
    slot.tile->setVisible(false);
    slot.index.reset();
    slot.tooltipArea->setVisible(false);
    slot.overlayHovered = false;
  }
}

void VirtualGridTilePool::invalidate() {
  for (Slot& slot : m_slots) {
    slot.index.reset();
  }
}

bool VirtualGridTilePool::invalidateItem(std::size_t index) {
  Slot* slot = slotForItem(index);
  if (slot == nullptr) {
    return false;
  }
  slot->index.reset();
  return true;
}

void VirtualGridTilePool::setOverlayHovered(std::size_t index, bool hovered) {
  Slot* slot = slotForItem(index);
  if (slot == nullptr || slot->overlayHovered == hovered) {
    return;
  }
  m_adapter->applyOverlayHover(*slot->tile, hovered);
  slot->overlayHovered = hovered;
  updateTooltipAnchor(*slot, index, hovered);
  slot->tooltipArea->requestTooltipRefresh();
}

void VirtualGridTilePool::refreshTooltip(std::size_t index) {
  if (const Slot* slot = slotForItem(index)) {
    slot->tooltipArea->requestTooltipRefresh();
  }
}

VirtualGridTilePool::Slot* VirtualGridTilePool::slotForItem(std::size_t index) {
  const auto slot = std::ranges::find(m_slots, std::optional(index), &Slot::index);
  return slot == m_slots.end() ? nullptr : &*slot;
}

void VirtualGridTilePool::updateTooltipAnchor(const Slot& slot, std::size_t index, bool overlayHovered) {
  InputArea& area = *slot.tooltipArea;
  const auto insets = m_adapter->itemTooltipAnchorInsets(index, area.width(), area.height(), overlayHovered);
  if (insets.has_value()) {
    area.setTooltipAnchorInsets(*insets);
  } else {
    area.clearTooltipAnchorInsets();
  }
}
