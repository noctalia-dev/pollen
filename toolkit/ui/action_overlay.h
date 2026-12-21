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
  template <class Surface> struct ActionOverlayState;

  // The hit area takes its size from the content and leaves child controls interactive.
  class ActionItem final : public InputArea {
  public:
    ActionItem(std::unique_ptr<Flex> content, std::function<void()> onActivate, ActionOverlayOptions options);
    // Keep the current action highlighted when the pointer leaves. Focus still owns the ring.
    void setHighlighted(bool highlighted);

  private:
    LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override;
    void doArrange(Renderer& renderer, const LayoutRect& rect) override;
    void doLayout(Renderer& renderer) override;
    std::shared_ptr<ActionOverlayState<Flex>> m_action;
  };

  [[nodiscard]] std::unique_ptr<ActionItem>
  actionItem(std::unique_ptr<Flex> content, std::function<void()> onActivate, ActionOverlayOptions options);
} // namespace ui
