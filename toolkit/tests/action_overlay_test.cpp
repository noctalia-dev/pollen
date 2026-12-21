#include "core/input/keybind_matcher.h"
#include "render/render_target.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/rect_node.h"
#include "tests/test_check.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"

#include <linux/input-event-codes.h>
#include <utility>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace {
  void key(InputDispatcher& input, std::uint32_t sym) {
    InputDispatcher::noteKeyPress(sym);
    input.keyEvent(sym, 0, 0, true);
    input.keyEvent(sym, 0, 0, false);
  }

  void click(InputDispatcher& input, float x, float y) {
    InputDispatcher::notePointerPress();
    input.pointerMotion(x, y, 1);
    TEST_CHECK(input.pointerButton(x, y, BTN_LEFT, true, 2, 0, false));
    TEST_CHECK(input.pointerButton(x, y, BTN_LEFT, false, 3, 0, false));
  }

  void fixedCard() {
    auto card = ui::box({.width = 80, .height = 40});
    Label* label = nullptr;
    card->addChild(ui::label({.out = &label, .text = "Settings"}));
    int activations = 0;
    int redraws = 0;
    addActionOverlay(
        *card, [&] { ++activations; },
        {.parts = {{label, ColorRole::OnSurfaceVariant}}, .requestRedraw = [&] { ++redraws; }}
    );
    InputDispatcher input;
    input.setSceneRoot(card.get());
    TEST_CHECK(card->style().fill == palette.surfaceContainerLow && label->color() == palette.onSurfaceVariant);
    input.pointerEnter(10, 10, 1);
    TEST_CHECK(redraws == 1 && card->style().fill == palette.hover);
    TEST_CHECK(label->color() == palette.onHover);
    key(input, XKB_KEY_Tab);
    TEST_CHECK(input.focusedArea() == input.hoveredArea());
    TEST_CHECK(card->style().borderWidth == Style::focusRingWidth);
    input.pointerLeave();
    TEST_CHECK(card->style().border == palette.secondary && label->color() == palette.onHover);
    key(input, XKB_KEY_Return);
    key(input, XKB_KEY_space);
    TEST_CHECK(activations == 2);
    InputDispatcher::notePointerPress();
    TEST_CHECK(card->style().border == palette.outlineVariant && label->color() == palette.onSurfaceVariant);
    click(input, 70, 35);
    TEST_CHECK(activations == 3);
  }

  void wrappingRow(Renderer& renderer) {
    int actions = 0;
    int nested = 0;
    Flex* row = nullptr;
    auto content = ui::row(
        {.out = &row,
         .wrap = true,
         .gap = 4,
         .padding = 4,
         .styleRadius = Style::radiusMd,
         .flexGrow = 1,
         .visible = false},
        ui::box({.width = 40, .height = 20}),
        ui::inputArea({.width = 40, .height = 20, .onClick = [&](const auto&) { ++nested; }})
    );
    auto item = ui::actionItem(std::move(content), [&] { ++actions; }, {.style = {}});
    auto* area = item.get();
    auto host = ui::row({.padding = 8, .width = 120}, std::move(item));
    InputDispatcher input;
    input.setSceneRoot(host.get());
    TEST_CHECK(!input.firstTabFocusUnder(host.get()));
    area->setVisible(true);
    area->layout(renderer);
    TEST_CHECK(area->width() == 92 && area->height() == 28);
    host->layout(renderer);
    TEST_CHECK(input.inputAreaAt(108, 20) == area);
    TEST_CHECK(!input.inputAreaAt(20, 50));
    host->setSize(76, 0);
    host->layout(renderer);
    TEST_CHECK(area->width() == 60 && area->height() == 52);
    TEST_CHECK(row->x() == 0 && row->y() == 0 && row->width() == area->width() && row->height() == area->height());
    TEST_CHECK(!input.inputAreaAt(108, 20));
    TEST_CHECK(input.inputAreaAt(65, 57) == area);
    click(input, 20, 45);
    TEST_CHECK(nested == 1 && actions == 0);
    click(input, 65, 57);
    TEST_CHECK(nested == 1 && actions == 1);
    key(input, XKB_KEY_Tab);
    TEST_CHECK(input.focusedArea() == area);
    key(input, XKB_KEY_space);
    TEST_CHECK(actions == 2);
  }

  void highlightUnderPointer() {
    Label* label = nullptr;
    auto content = ui::row(
        {.padding = Style::spaceSm, .styleRadius = Style::radiusMd}, ui::label({.out = &label, .text = "Wind"})
    );
    auto* row = content.get();
    ui::ActionItem* action = nullptr;
    bool highlighted = false;
    auto item = ui::actionItem(
        std::move(content),
        [&] {
          highlighted = !highlighted;
          action->setHighlighted(highlighted);
        },
        {.style = {}, .parts = {{label, ColorRole::OnSurfaceVariant}}}
    );
    action = item.get();
    item->setRetainsFocusOnPointerRelease(true);
    item->setSize(80, 40);
    const auto& background = dynamic_cast<const RectNode&>(*row->children().front()).style();
    InputDispatcher input;
    input.setSceneRoot(item.get());
    input.pointerEnter(5, 5, 1);
    TEST_CHECK(background.borderWidth == 0 && background.fill == palette.hover);
    click(input, 5, 5);
    TEST_CHECK(background.border == palette.secondary && background.fill == palette.hover);
    TEST_CHECK(label->color() == palette.onHover);
    input.pointerLeave();
    TEST_CHECK(background.border == palette.secondary && background.fill == palette.hover);
    input.pointerEnter(5, 5, 4);
    click(input, 5, 5);
    TEST_CHECK(background.borderWidth == 0 && background.fill == palette.hover);
    input.pointerLeave();
    TEST_CHECK(background.fill == clearColor() && label->color() == palette.onSurfaceVariant);
    key(input, XKB_KEY_Return);
    TEST_CHECK(background.border == palette.secondary && background.fill == palette.hover);
    input.setFocus(nullptr);
    TEST_CHECK(background.borderWidth == 0 && background.fill == palette.hover);
  }

  void overlayWithChildControl(Renderer& renderer) {
    int open = 0;
    int play = 0;
    Button* button = nullptr;
    auto host =
        ui::row({.width = 120, .height = 48}, ui::button({.out = &button, .minWidth = 40, .onClick = [&] { ++play; }}));
    button->setZIndex(4);
    auto& overlay = addActionOverlay(*host, [&] { ++open; }, {.style = {}});
    overlay.setZIndex(3);
    host->layout(renderer);
    overlay.setSize(host->width(), host->height());
    InputDispatcher input;
    input.setSceneRoot(host.get());
    click(input, 100, 24);
    TEST_CHECK(overlay.hovered() && open == 1);
    click(input, 20, 24);
    TEST_CHECK(!overlay.hovered() && play == 1 && open == 1);
  }
} // namespace

int main() {
  KeybindMatcher::setMatcher(KeybindAction::TabNext, [](auto sym, auto mods) { return !mods && sym == XKB_KEY_Tab; });
  Palette colors{};
  colors.surfaceContainerLow = rgba(0.2F, 0.2F, 0.2F);
  colors.onSurfaceVariant = rgba(0.8F, 0.8F, 0.8F);
  colors.hover = rgba(0.8F, 0.3F, 0.2F);
  colors.onHover = rgba(0.1F, 0.2F, 0.3F);
  colors.secondary = rgba(0.9F, 0.3F, 0.1F);
  colors.outlineVariant = rgba(0.4F, 0.5F, 0.6F);
  setPalette(colors);
  ScaledRenderer renderer;
  fixedCard();
  wrappingRow(renderer);
  highlightUnderPointer();
  overlayWithChildControl(renderer);
}
