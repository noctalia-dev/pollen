#include "core/input/keybind_matcher.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/rect_node.h"
#include "tests/test_check.h"
#include "tests/ui_test_renderer.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"

#include <algorithm>
#include <linux/input-event-codes.h>
#include <utility>
#include <vector>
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
    TEST_CHECK(redraws == 1 && card->style().fill == lerpColor(palette.surfaceContainerLow, palette.onSurface, 0.1F));
    TEST_CHECK(label->color() == lerpColor(palette.onSurfaceVariant, palette.onSurface, 0.38F));
    key(input, XKB_KEY_Tab);
    TEST_CHECK(input.focusedArea() == input.hoveredArea());
    TEST_CHECK(card->style().borderWidth == Style::focusRingWidth);
    input.pointerLeave();
    TEST_CHECK(
        card->style().border == palette.secondary
        && label->color() == lerpColor(palette.onSurfaceVariant, palette.onSurface, 0.38F)
    );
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

  void choiceUnderPointer() {
    Label* label = nullptr;
    auto content = ui::row(
        {.padding = Style::spaceSm, .styleRadius = Style::radiusMd}, ui::label({.out = &label, .text = "Wind"})
    );
    auto* row = content.get();
    ui::ActionItem* action = nullptr;
    bool chosen = false;
    auto item = ui::actionItem(
        std::move(content),
        [&] {
          chosen = !chosen;
          action->setChosen(chosen);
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
    const auto hover = lerpColor(clearColor(), palette.onSurface, 0.10F);
    const auto active = lerpColor(palette.surface, palette.primary, 0.20F);
    const auto activeHover = lerpColor(palette.surface, palette.primary, 0.28F);
    TEST_CHECK(background.borderWidth == 0 && background.fill == hover);
    item->dispatchPress(5, 5, BTN_LEFT, true);
    TEST_CHECK(background.fill == lerpColor(clearColor(), palette.onSurface, 0.16F));
    item->dispatchCancel();
    TEST_CHECK(background.fill == hover);
    click(input, 5, 5);
    TEST_CHECK(background.borderWidth == 0 && background.fill == activeHover);
    TEST_CHECK(label->color() == palette.onSurface);
    input.pointerLeave();
    TEST_CHECK(background.borderWidth == 0 && background.fill == active);
    input.pointerEnter(5, 5, 4);
    click(input, 5, 5);
    TEST_CHECK(background.borderWidth == 0 && background.fill == hover);
    input.pointerLeave();
    TEST_CHECK(background.fill == clearColor() && label->color() == palette.onSurfaceVariant);
    key(input, XKB_KEY_Return);
    TEST_CHECK(background.border == palette.secondary && background.fill == activeHover);
    input.setFocus(nullptr);
    TEST_CHECK(background.borderWidth == 0 && background.fill == active);
  }

  void splitActions(Renderer& renderer, bool rtl, bool largeText = false) {
    Style::setRtl(rtl);
    // Reproduce a palette where tinting the panel surface would give the exact off color.
    const auto saved = palette;
    auto colors = saved;
    colors.surfaceContainerHigh = resolveColorSpec(selectionFill());
    setPalette(colors);
    int toggles = 0, menus = 0, secondary = 0;
    constexpr float scale = 1.25F;
    auto tile = ui::splitButton({
        .glyph = "wifi",
        .scale = scale,
        .onClick = [&] { ++toggles; },
        .onRightClick = [&] { ++secondary; },
        .onDetails = [&] { ++menus; },
    });
    tile->setLabels("Wi-Fi", "Studio");
    tile->setState(true, true);
    // A fractional width puts the join between pixels, where position snapping could separate the halves.
    LayoutConstraints bounds;
    bounds.setExactWidth(220.6F);
    const auto size = tile->measure(renderer, bounds);
    if (largeText) {
      TEST_CHECK(size.height > Style::controlHeightLg * scale);
    }
    tile->setSize(size.width, size.height);
    tile->layout(renderer);
    auto& action = tile->action();
    auto& details = *tile->details();
    TEST_NEAR(action.height(), size.height, 0.001F);
    TEST_NEAR(details.height(), size.height, 0.001F);
    const Separator* divider = nullptr;
    for (const auto& child : details.children()) {
      if (const auto* rule = dynamic_cast<const Separator*>(child.get())) {
        divider = rule;
      }
    }
    TEST_CHECK(divider && divider->children().front()->height() > 0);
    TEST_NEAR(divider->x(), rtl ? details.width() - divider->width() : 0.0F, 0.001F);
    TEST_NEAR(divider->height() + 2 * divider->y(), details.height(), 0.001F);
    TEST_CHECK(rtl ? details.x() < action.x() : action.x() < details.x());
    TEST_NEAR(
        rtl ? details.x() + details.width() : action.x() + action.width(), rtl ? action.x() : details.x(), 0.001F
    );
    const auto& left = dynamic_cast<const RectNode&>(*action.children().front()).style();
    const auto& right = dynamic_cast<const RectNode&>(*details.children().front()).style();
    const auto active = lerpColor(palette.surfaceContainerHigh, palette.primary, 0.20F);
    const auto activeHover = lerpColor(palette.surfaceContainerHigh, palette.primary, 0.28F);
    TEST_CHECK(left.fill == active && right.fill == active);
    InputDispatcher input;
    input.setSceneRoot(tile.get());
    const auto mainX = action.x() + action.width() / 2;
    const auto detailX = details.x() + details.width() / 2;
    const auto y = tile->height() / 2;
    input.pointerEnter(mainX, y, 1);
    TEST_CHECK(left.fill == activeHover && right.fill == active);
    TEST_CHECK(left.borderWidth == 0 && right.borderWidth == 0);
    TEST_CHECK(input.pointerButton(mainX, y, BTN_LEFT, true, 2, 0, false));
    TEST_CHECK(left.fill == lerpColor(palette.surfaceContainerHigh, palette.primary, 0.35F) && right.fill == active);
    TEST_CHECK(input.pointerButton(mainX, y, BTN_LEFT, false, 3, 0, false));
    TEST_CHECK(toggles == 1 && menus == 0);
    TEST_CHECK(input.pointerButton(mainX, y, BTN_RIGHT, true, 4, 0, false));
    TEST_CHECK(input.pointerButton(mainX, y, BTN_RIGHT, false, 5, 0, false));
    TEST_CHECK(secondary == 1 && toggles == 1);
    click(input, detailX, y);
    TEST_CHECK(toggles == 1 && menus == 1);
    TEST_CHECK(left.fill == active && right.fill == activeHover);
    input.setFocus(nullptr);
    key(input, XKB_KEY_Tab);
    TEST_CHECK(input.focusedArea() == action.inputArea());
    TEST_CHECK(left.fill == activeHover && left.border == palette.secondary);
    TEST_NEAR(left.borderWidth, Style::focusRingWidth * scale, 0.001F);
    TEST_CHECK(right.borderWidth == 0);
    key(input, XKB_KEY_Return);
    key(input, XKB_KEY_Tab);
    TEST_CHECK(input.focusedArea() == details.inputArea() && left.borderWidth == 0);
    key(input, XKB_KEY_Return);
    TEST_CHECK(toggles == 2 && menus == 2);
    input.setFocus(nullptr);
    input.pointerLeave();
    tile->setState(true, false);
    TEST_CHECK(left.fill == palette.surfaceContainerHigh && right.fill == left.fill && left.fill != active);
    tile->setState(false, false);
    click(input, detailX, y);
    TEST_CHECK(menus == 3 && !action.enabled() && details.enabled());
    setPalette(saved);
    Style::setRtl(false);
  }

  void segmentStates(Renderer& renderer) {
    auto group = ui::segmented({
        .options = std::vector<ui::SegmentedOption>{{.label = "Daily"}, {.label = "Hourly"}},
        .equalSegmentWidths = true,
        .width = 280,
    });
    group->layout(renderer);
    auto& first = *group->segmentButton(0);
    auto& second = *group->segmentButton(1);
    const auto& track = dynamic_cast<const RectNode&>(*group->children().front()).style();
    const auto& left = dynamic_cast<const RectNode&>(*first.children().front()).style();
    const auto& right = dynamic_cast<const RectNode&>(*second.children().front()).style();
    const auto rest = lerpColor(palette.surfaceContainerHigh, palette.primary, 0.20F);
    const auto restHover = lerpColor(palette.surfaceContainerHigh, palette.primary, 0.28F);
    TEST_CHECK(track.fill == palette.surfaceContainerHigh);
    TEST_CHECK(right.fill.a == 0 && left.fill == rest);
    TEST_CHECK(first.label()->color() == palette.onSurface && second.label()->color() == palette.onSurfaceVariant);
    group->setSurfaceOpacity(0.75F);
    TEST_NEAR(track.fill.a, 0.75F, 0.001F);
    InputDispatcher input;
    input.setSceneRoot(group.get());
    const float x = second.x() + second.width() / 2;
    const float y = group->height() / 2;
    input.pointerEnter(x, y, 1);
    TEST_CHECK(right.fill == lerpColor(clearColor(), palette.onSurface, 0.1F));
    TEST_CHECK(left.fill == rest && second.label()->color() == palette.onSurface);
    click(input, x, y);
    TEST_CHECK(group->selectedIndex() == 1 && right.fill == restHover);
    input.pointerLeave();
    TEST_CHECK(left.fill.a == 0 && right.fill == rest);
    TEST_CHECK(first.label()->color() == palette.onSurfaceVariant && second.label()->color() == palette.onSurface);
    key(input, XKB_KEY_Tab);
    TEST_CHECK(right.border == palette.secondary && left.borderWidth == 0);
  }

  void segmentsTouchAtFractionalScale(bool rtl) {
    class FractionalRenderer final : public UiTestRenderer {
    public:
      float renderScale() const noexcept override { return 1.25F; }
    } renderer;
    Style::setRtl(rtl);
    auto group = ui::segmented({
        .options = std::vector<ui::SegmentedOption>{
            {.label = "Built-in"}, {.label = "From wallpaper"}, {.label = "Community"}, {.label = "Custom"}
        },
    });
    group->layout(renderer);
    std::vector<const Node*> row;
    for (const auto& child : group->children()) {
      if (dynamic_cast<const Button*>(child.get()) || dynamic_cast<const Separator*>(child.get())) {
        row.push_back(child.get());
      }
    }
    std::ranges::sort(row, {}, [](const Node* node) { return node->x(); });
    TEST_CHECK(row.size() == 7);
    for (std::size_t i = 1; i < row.size(); ++i) {
      TEST_NEAR(row[i - 1]->x() + row[i - 1]->width(), row[i]->x(), 0.001F);
    }
    TEST_NEAR(row[1]->width() * 1.25F, 1.0F, 0.001F);
    Style::setRtl(false);
  }

  void shortSeparatorsStaySolid(Renderer& renderer) {
    const auto edgeAlpha = [&](float height) {
      auto rule = ui::separator({.orientation = SeparatorOrientation::VerticalRule, .height = height});
      rule->layout(renderer);
      return dynamic_cast<const RectNode&>(*rule->children().front()).style().gradientStops.front().color.a;
    };
    TEST_CHECK(edgeAlpha(Style::controlHeight) == 1.0F);
    TEST_CHECK(edgeAlpha(200.0F) == 0.0F);
  }

  void radioFocus(Renderer& renderer) {
    auto radio = ui::radioButton({});
    radio->layout(renderer);
    const auto& outer = dynamic_cast<const Box&>(*radio->children().front());
    InputDispatcher input;
    input.setSceneRoot(radio.get());
    key(input, XKB_KEY_Tab);
    TEST_CHECK(outer.style().border == palette.secondary && outer.style().borderWidth == Style::focusRingWidth);
    TEST_CHECK(outer.style().fill == lerpColor(palette.surface, palette.onSurface, 0.1F));
    key(input, XKB_KEY_Return);
    TEST_CHECK(radio->checked());
    InputDispatcher::notePointerPress();
    TEST_CHECK(outer.style().border == palette.primary && outer.style().borderWidth == Style::borderWidth);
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
  KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto sym, auto mods) {
    return !mods && sym == XKB_KEY_Return;
  });
  KeybindMatcher::setMatcher(KeybindAction::TabNext, [](auto sym, auto mods) { return !mods && sym == XKB_KEY_Tab; });
  Palette colors{};
  colors.surfaceContainerLow = rgba(0.2F, 0.2F, 0.2F);
  colors.onSurfaceVariant = rgba(0.8F, 0.8F, 0.8F);
  colors.surface = rgbHex(0x191724);
  colors.onSurface = rgbHex(0xE0DEF4);
  colors.primary = rgbHex(0xEBBCBA);
  colors.surfaceContainerHigh = rgbHex(0x383838);
  colors.secondary = rgba(0.9F, 0.3F, 0.1F);
  colors.outlineVariant = rgba(0.4F, 0.5F, 0.6F);
  setPalette(colors);
  UiTestRenderer renderer;
  fixedCard();
  wrappingRow(renderer);
  choiceUnderPointer();
  overlayWithChildControl(renderer);
  splitActions(renderer, false);
  splitActions(renderer, true);
  UiTestRenderer largeText(2.0F);
  splitActions(largeText, false, true);
  splitActions(largeText, true, true);
  radioFocus(renderer);
  shortSeparatorsStaySolid(renderer);
  segmentsTouchAtFractionalScale(false);
  segmentsTouchAtFractionalScale(true);
  segmentStates(renderer);
}
