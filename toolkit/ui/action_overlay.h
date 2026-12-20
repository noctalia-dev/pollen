#pragma once

#include "render/scene/input_area.h"
#include "ui/item_state.h"

#include <functional>
#include <memory>
#include <vector>

class Box;
class Flex;

struct ActionOverlayOptions {
  bool chosen = false;
  ItemStyle style{.restFill = colorSpecFromRole(ColorRole::SurfaceContainerLow), .borderAtRest = true};
  // Borrowed nodes must live as long as the action.
  std::vector<ItemPart> parts{};
  std::function<void()> requestRedraw{};
};

// Fixed bounds. Resize the returned Flex overlay with its surface after layout.
void addActionOverlay(Box& box, std::function<void()> onActivate, ActionOverlayOptions options = {});
InputArea& addActionOverlay(Flex& surface, std::function<void()> onActivate, ActionOverlayOptions options);

namespace ui {
  // The hit area takes its size from the content and leaves child controls interactive.
  [[nodiscard]] std::unique_ptr<InputArea>
  actionItem(std::unique_ptr<Flex> content, std::function<void()> onActivate, ActionOverlayOptions options);
} // namespace ui
