#pragma once

#include "render/scene/node.h"
#include "ui/item_state.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

class InputArea;
class VirtualGridAdapter;

// The recycled tiles of a VirtualGridView and which item each one shows. A tile is only rebound when its item or
// state changes, so per-tile resources such as thumbnails survive scrolling.
//
// Every tile has an area above it that carries the item's tooltip and cursor shape.
class VirtualGridTilePool {
public:
  struct Callbacks {
    // Pointer position within the cell of item `index`.
    std::function<void(std::size_t index, float x, float y)> onMotion;
    std::function<void(std::optional<std::size_t> index)> onLeave;
  };

  struct Cell {
    std::size_t index = 0;
    LayoutRect rect{};
    bool visible = false; // in the viewport rather than in the overscan
    ItemState state{};
    bool overlayHovered = false;
  };

  // Tiles become children of `canvas`, their tooltip areas children of `inputArea`. Both must outlive the pool.
  VirtualGridTilePool(Node& canvas, InputArea& inputArea, Callbacks callbacks);

  // Destroys the tiles of the previous adapter.
  void setAdapter(VirtualGridAdapter* adapter);
  void setCursorShape(std::uint32_t shape);

  std::size_t size() const noexcept { return m_slots.size(); }
  // Creates tiles until there are `count`, or until the adapter stops providing them.
  void grow(std::size_t count);
  // Shows an item in a slot for the current layout pass.
  void place(std::size_t slotIndex, const Cell& cell, Renderer& renderer);
  // Ends the layout pass: hides and releases the tiles it did not place.
  void retireUnplaced(Renderer& renderer);

  // Rebind on the next layout. invalidateItem() returns false when no tile shows the item.
  void invalidate();
  bool invalidateItem(std::size_t index);

  void setOverlayHovered(std::size_t index, bool hovered);
  // Hides the tooltips after a press the adapter consumed, until the hover target changes.
  void setTooltipsSuppressed(bool suppressed) noexcept { m_tooltipsSuppressed = suppressed; }
  void refreshTooltip(std::size_t index);

private:
  struct Slot {
    Node* tile = nullptr;
    InputArea* tooltipArea = nullptr;
    std::optional<std::size_t> index;
    ItemState state{};
    bool overlayHovered = false;
    bool placed = false;
  };

  Slot* slotForItem(std::size_t index);
  void updateTooltipAnchor(const Slot& slot, std::size_t index, bool overlayHovered);

  Node& m_canvas;
  InputArea& m_inputArea;
  Callbacks m_callbacks;
  VirtualGridAdapter* m_adapter = nullptr;
  std::vector<Slot> m_slots;
  std::uint32_t m_cursorShape = 0;
  bool m_tooltipsSuppressed = false;
};
