#include "ui/action_overlay.h"

#include "core/input/key_symbols.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/scene/input_dispatcher.h"
#include "ui/builders.h"

#include <linux/input-event-codes.h>
#include <utility>

template <class Surface> struct ui::ActionOverlayState {
  InputArea& area;
  Surface& surface;
  std::function<void()> onActivate;
  ActionOverlayOptions options;
  bool highlighted = false;

  void paint(bool redraw) const {
    applyItemState(
        surface,
        {.chosen = options.chosen,
         .target = area.focused() && (highlighted || InputDispatcher::keyboardModality()),
         .hovered = area.hovered() || highlighted,
         .enabled = area.enabled()},
        options.parts, options.style
    );
    if (redraw && options.requestRedraw) {
      options.requestRedraw();
    }
  }
};

namespace {
  template <class Surface>
  auto
  configureAction(InputArea& area, Surface& surface, std::function<void()> onActivate, ActionOverlayOptions options) {
    auto action =
        std::make_shared<ui::ActionOverlayState<Surface>>(area, surface, std::move(onActivate), std::move(options));
    const auto refresh = [action] { action->paint(true); };
    const auto activate = [action] {
      // Activation can destroy the area and both of its callbacks.
      const auto keepAlive = action;
      keepAlive->onActivate();
    };
    area.setFocusable(true);
    area.setTabStop(true);
    area.setAcceptedButtons(InputArea::buttonMask(BTN_LEFT));
    area.setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
    area.setOnEnter([refresh](const auto&) { refresh(); });
    area.setOnLeave(refresh);
    area.setOnFocusGain(refresh);
    area.setOnFocusLoss(refresh);
    area.setOnKeyboardModalityChange(refresh);
    area.setOnClick([activate](const auto&) { activate(); });
    area.setOnKeyDown([activate](const auto& key) {
      if (KeySymbol::isEnterOrSpace(key.sym)) {
        activate();
      }
    });
    action->paint(false);
    return action;
  }

  template <class Surface>
  InputArea& addOverlay(Surface& surface, std::function<void()> onActivate, ActionOverlayOptions options) {
    auto area = ui::inputArea({.width = surface.width(), .height = surface.height(), .participatesInLayout = false});
    auto& result = *area;
    configureAction(result, surface, std::move(onActivate), std::move(options));
    surface.addChild(std::move(area));
    return result;
  }

} // namespace

void addActionOverlay(Box& box, std::function<void()> onActivate, ActionOverlayOptions options) {
  addOverlay(box, std::move(onActivate), std::move(options));
}

InputArea& addActionOverlay(Flex& surface, std::function<void()> onActivate, ActionOverlayOptions options) {
  return addOverlay(surface, std::move(onActivate), std::move(options));
}

namespace ui {
  ActionItem::ActionItem(
      std::unique_ptr<Flex> content, std::function<void()> onActivate, ActionOverlayOptions options
  ) {
    setFlexGrow(content->flexGrow());
    setVisible(content->visible());
    content->setVisible(true);
    auto& surface = *content;
    addChild(std::move(content));
    m_action = configureAction(*this, surface, std::move(onActivate), std::move(options));
  }

  void ActionItem::setHighlighted(bool highlighted) {
    if (m_action->highlighted != highlighted) {
      m_action->highlighted = highlighted;
      m_action->paint(true);
    }
  }

  LayoutSize ActionItem::doMeasure(Renderer& renderer, const LayoutConstraints& constraints) {
    return m_action->surface.measure(renderer, constraints);
  }

  void ActionItem::doArrange(Renderer& renderer, const LayoutRect& rect) {
    setPosition(rect.x, rect.y);
    setFrameSize(rect.width, rect.height);
    m_action->surface.arrange(renderer, {.width = rect.width, .height = rect.height});
  }

  void ActionItem::doLayout(Renderer& renderer) {
    auto& content = m_action->surface;
    content.layout(renderer);
    setFrameSize(content.width(), content.height());
  }

  std::unique_ptr<ActionItem>
  actionItem(std::unique_ptr<Flex> content, std::function<void()> onActivate, ActionOverlayOptions options) {
    return std::make_unique<ActionItem>(std::move(content), std::move(onActivate), std::move(options));
  }
} // namespace ui
