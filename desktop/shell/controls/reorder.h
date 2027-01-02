#pragma once

#include "render/scene/input_dispatcher.h"
#include "render/scene/node.h"
#include "ui/controls/list_drag.h"
#include "ui/drag_drop_controller.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct PointerEvent;

namespace shell::reorder {
  struct Position {
    std::size_t lane, index;
    bool operator==(const Position&) const = default;
  };

  struct Move {
    Position from, to; // Insertion boundaries refer to the list before removal.
  };

  inline bool canMoveItem(
      const std::vector<std::string>& from, std::size_t index, const std::vector<std::string>& into,
      std::size_t insertion
  ) {
    if (index >= from.size() || insertion > into.size()) {
      return false;
    }
    if (&from == &into) {
      for (auto i = std::min(index, insertion); i < std::max(index + 1, insertion); ++i) {
        if (from[i] != from[index]) {
          return true;
        }
      }
      return false;
    }
    return true;
  }

  inline bool
  moveItem(std::vector<std::string>& from, std::size_t index, std::vector<std::string>& into, std::size_t insertion) {
    if (!canMoveItem(from, index, into, insertion)) {
      return false;
    }
    if (&from == &into) {
      return moveListItem(from, index, insertion);
    }
    into.insert(into.begin() + static_cast<std::ptrdiff_t>(insertion), std::move(from[index]));
    from.erase(from.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
  }

  struct Item {
    Position position;
    LayoutRect hit;
    Node* content;
  };

  struct Target {
    Position position;
    LayoutRect hit;
    LayoutRect line;
    LayoutRect hint{};
  };

  class Overlay {
  public:
    Overlay(Node& root, float scale, InputDispatcher::CursorShapeCallback cursor, std::function<bool(Move)> accepts);
    ~Overlay();
    void sync(std::span<const Item> items, std::span<const Target> targets, bool scrolling = false);
    std::optional<Move> onPointerEvent(const PointerEvent& event);
    void cancel();
    bool dragging() const noexcept { return m_controller.state() == DragDropController::State::Dragging; }
    bool active() const noexcept { return m_controller.state() != DragDropController::State::Idle; }

  private:
    struct Source {
      Item item;
      DragSource* node;
      RenderProxyNode* proxy = nullptr;
    };
    struct Zone {
      Position position;
      LayoutRect line;
      DropZone* node;
      Box* hint = nullptr;
    };
    void updateVisuals();
    void clearDrag();

    Node* m_layer;
    Node* m_preview;
    Box* m_highlight = nullptr;
    Box* m_marker = nullptr;
    DragDropController m_controller;
    InputDispatcher m_input;
    std::function<bool(Move)> m_accepts;
    std::vector<Source> m_sources;
    std::vector<Zone> m_zones;
    std::optional<Move> m_pending;
  };
} // namespace shell::reorder
