#include "ui/action_overlay.h"

#include "core/input/key_symbols.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/scene/input_dispatcher.h"
#include "ui/builders.h"

#include <linux/input-event-codes.h>
#include <utility>

namespace {
  template <class Surface>
  void
  configureAction(InputArea& area, Surface& surface, std::function<void()> onActivate, ActionOverlayOptions options) {
    struct Action {
      InputArea& area;
      Surface& surface;
      std::function<void()> onActivate;
      ActionOverlayOptions options;

      void paint(bool redraw) const {
        applyItemState(
            surface,
            {.chosen = options.chosen,
             .target = area.focused() && InputDispatcher::keyboardModality(),
             .hovered = area.hovered()},
            options.parts, options.style
        );
        if (redraw && options.requestRedraw) {
          options.requestRedraw();
        }
      }
    };

    auto action = std::make_shared<Action>(area, surface, std::move(onActivate), std::move(options));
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
  }

  template <class Surface>
  InputArea& addOverlay(Surface& surface, std::function<void()> onActivate, ActionOverlayOptions options) {
    auto area = ui::inputArea({.width = surface.width(), .height = surface.height(), .participatesInLayout = false});
    auto& result = *area;
    configureAction(result, surface, std::move(onActivate), std::move(options));
    surface.addChild(std::move(area));
    return result;
  }

  class ActionItem final : public InputArea {
  public:
    ActionItem(std::unique_ptr<Flex> content, std::function<void()> onActivate, ActionOverlayOptions options)
        : m_content(*content) {
      setFlexGrow(content->flexGrow());
      setVisible(content->visible());
      content->setVisible(true);
      addChild(std::move(content));
      configureAction(*this, m_content, std::move(onActivate), std::move(options));
    }

  private:
    LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
      return m_content.measure(renderer, constraints);
    }

    void doArrange(Renderer& renderer, const LayoutRect& rect) override {
      setPosition(rect.x, rect.y);
      setFrameSize(rect.width, rect.height);
      m_content.arrange(renderer, {.width = rect.width, .height = rect.height});
    }

    void doLayout(Renderer& renderer) override {
      m_content.layout(renderer);
      setFrameSize(m_content.width(), m_content.height());
    }

    Flex& m_content;
  };
} // namespace

void addActionOverlay(Box& box, std::function<void()> onActivate, ActionOverlayOptions options) {
  addOverlay(box, std::move(onActivate), std::move(options));
}

InputArea& addActionOverlay(Flex& surface, std::function<void()> onActivate, ActionOverlayOptions options) {
  return addOverlay(surface, std::move(onActivate), std::move(options));
}

std::unique_ptr<InputArea>
ui::actionItem(std::unique_ptr<Flex> content, std::function<void()> onActivate, ActionOverlayOptions options) {
  return std::make_unique<ActionItem>(std::move(content), std::move(onActivate), std::move(options));
}
