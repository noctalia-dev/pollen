#include "ui/action_overlay.h"

#include "core/input/key_symbols.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/box.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <linux/input-event-codes.h>
#include <memory>
#include <utility>

void addActionOverlay(Box& box, std::function<void()> onActivate, ActionOverlayOptions options) {
  auto area = std::make_unique<InputArea>();
  area->setSize(box.width(), box.height());
  area->setFocusable(true);
  area->setTabStop(true);
  area->setAcceptedButtons(InputArea::buttonMask(BTN_LEFT));
  area->setCursorShape(4);
  auto* ptr = area.get();
  auto* bg = &box;
  auto visual = [ptr, bg, options] {
    const bool focused = ptr->focused() && InputDispatcher::keyboardModality();
    const bool hovered = ptr->hovered();
    bg->setFill(colorSpecFromRole(options.selected ? ColorRole::PrimaryContainer : ColorRole::SurfaceContainerLow));
    if (!options.borderAtRest && !focused && !hovered) {
      bg->clearBorder();
      return;
    }
    bg->setBorder(
        itemStateBorder(options.selected, focused, hovered), focused ? Style::focusRingWidth : Style::borderWidth
    );
  };
  area->setOnEnter([visual](const auto&) { visual(); });
  area->setOnLeave(visual);
  area->setOnFocusGain(visual);
  area->setOnFocusLoss(visual);
  area->setOnKeyboardModalityChange(visual);
  area->setOnClick([onActivate](const auto&) { onActivate(); });
  area->setOnKeyDown([onActivate = std::move(onActivate)](const auto& key) {
    if (key.pressed && KeySymbol::isEnterOrSpace(key.sym)) {
      onActivate();
    }
  });
  box.addChild(std::move(area));
  visual();
}
