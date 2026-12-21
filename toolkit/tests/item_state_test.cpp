#include "render/scene/glyph_node.h"
#include "render/scene/image_node.h"
#include "render/scene/rect_node.h"
#include "tests/test_check.h"
#include "ui/builders.h"
#include "ui/item_state.h"

#include <memory>

namespace {
  void mixedRow(Palette colors) {
    Label* title = nullptr;
    Label* detail = nullptr;
    Glyph* pin = nullptr;
    Box* swatch = nullptr;
    Button* action = nullptr;
    const auto sample = rgbHex(0x00AABB);
    auto row = ui::row(
        {.styleRadius = Style::radiusMd}, ui::column({}, ui::label({.out = &title}), ui::label({.out = &detail})),
        ui::glyph({.out = &pin}), ui::box({.out = &swatch, .fill = fixedColorSpec(sample)}),
        ui::button({.out = &action, .text = "Remove"})
    );
    auto* thumbnail = static_cast<ImageNode*>(row->addChild(std::make_unique<ImageNode>()));
    thumbnail->setTint(sample);
    const auto buttonColor = action->label()->color();
    const auto& glyph = dynamic_cast<const GlyphNode&>(*pin->children().front());
    const auto& background = dynamic_cast<const RectNode&>(*row->children().front()).style();
    const ItemPart parts[] = {{title}, {detail, ColorRole::OnSurfaceVariant}, {pin, ColorRole::Primary}};
    const ItemStyle style{.restFill = colorSpecFromRole(ColorRole::SurfaceContainerLow), .scale = 1.25F};

    Box cursor;
    applyItemState(cursor, {.target = true}, {}, style);
    const auto icon = applyItemState(*row, {.hovered = true}, parts, style);
    TEST_CHECK(cursor.style().fill == colors.hover && background.fill == cursor.style().fill);
    TEST_CHECK(cursor.style().border == colors.secondary && background.borderWidth == 0);
    TEST_NEAR(cursor.style().borderWidth, Style::focusRingWidth * style.scale, 0.001F);
    TEST_CHECK(title->color() == colors.onHover && detail->color() == title->color());
    TEST_CHECK(glyph.color() == title->color() && resolveColorSpec(icon) == title->color());
    TEST_CHECK(swatch->style().fill == sample && thumbnail->tint() == sample);
    TEST_CHECK(action->label()->color() == buttonColor);

    // Theme changes must not require a new pointer event or a slot rebind.
    colors.hover = rgbHex(0xBBEEFF);
    colors.onHover = rgbHex(0x001122);
    setPalette(colors);
    TEST_CHECK(background.fill == colors.hover && title->color() == colors.onHover);
    TEST_CHECK(glyph.color() == colors.onHover && resolveColorSpec(icon) == glyph.color());

    applyItemState(*row, {.target = true, .hovered = true}, parts, style);
    TEST_CHECK(background.fill == colors.hover && background.border == colors.secondary);
    applyItemState(*row, {.target = true, .dropTarget = true}, parts, style);
    TEST_CHECK(background.border == colors.primary);
    TEST_NEAR(background.borderWidth, Style::focusRingWidth * style.scale, 0.001F);
    applyItemState(*row, {}, parts, style);
    TEST_CHECK(background.fill == colors.surfaceContainerLow && background.borderWidth == 0);
    TEST_CHECK(title->color() == colors.onSurface && detail->color() == colors.onSurfaceVariant);
    TEST_CHECK(glyph.color() == colors.primary);
  }

  void outlineHighlight() {
    Style::setItemHighlight(Style::ItemHighlight::Outline);
    Box card;
    const ItemStyle style{.restFill = colorSpecFromRole(ColorRole::SurfaceContainerLow), .borderAtRest = true};
    const auto ink = applyItemState(card, {.hovered = true}, {}, style);
    TEST_CHECK(resolveColorSpec(ink) == palette.onSurface && card.style().fill == palette.surfaceContainerLow);
    TEST_CHECK(card.style().border == palette.hover && card.style().borderWidth == Style::borderWidth);
    applyItemState(card, {.chosen = true, .target = true, .hovered = true}, {}, style);
    TEST_CHECK(card.style().border == palette.secondary && card.style().fill == palette.primaryContainer);
    applyItemState(card, {.hovered = true, .destructive = true}, {}, style);
    TEST_CHECK(card.style().fill == palette.errorContainer);
    applyItemState(card, {}, {}, style);
    TEST_CHECK(card.style().border == palette.outlineVariant && card.style().fill == palette.surfaceContainerLow);
    Style::setItemHighlight(Style::ItemHighlight::Fill);
  }

  void selection() {
    Box decoration;
    decoration.setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
    auto* first = static_cast<Box*>(decoration.addChild(std::make_unique<Box>()));
    auto* second = static_cast<Box*>(decoration.addChild(std::make_unique<Box>()));
    const ItemStyle shared{.choiceSurface = ChoiceSurface::Decoration};
    const auto icon = applyItemState(*first, {.chosen = true, .target = true}, {}, shared);
    const auto other = applyItemState(*second, {.chosen = true, .hovered = true}, {}, shared);
    TEST_CHECK(first->style().fill == clearColor() && second->style().fill == clearColor());
    TEST_CHECK(icon == other && resolveColorSpec(icon) == palette.onPrimaryContainer);
    TEST_CHECK(first->style().border == palette.secondary && first->style().borderWidth == Style::focusRingWidth);
    TEST_CHECK(second->style().borderWidth == 0);

    Box outside;
    applyItemState(*first, {.chosen = true}, {}, shared);
    applyItemState(outside, {.target = true}, {}, shared);
    TEST_CHECK(first->style().fill == clearColor() && first->style().borderWidth == 0);
    TEST_CHECK(outside.style().fill == palette.hover && outside.style().border == palette.secondary);
    applyItemState(*second, {.chosen = true});
    TEST_CHECK(second->style().fill == palette.primaryContainer && second->style().borderWidth == 0);
    applyItemState(*second, {.chosen = true, .target = true, .hovered = true});
    TEST_CHECK(second->style().fill == palette.hover && second->style().border == palette.secondary);
    applyItemState(*second, {});
    TEST_CHECK(second->style().fill == clearColor() && second->style().borderWidth == 0);
  }

  void disabledAndDestructive() {
    Box card;
    const ItemStyle style{.borderAtRest = true};
    const auto warning = applyItemState(card, {.hovered = true, .destructive = true}, {}, style);
    TEST_CHECK(card.style().fill == palette.errorContainer && resolveColorSpec(warning) == palette.onErrorContainer);
    const auto idle = applyItemState(
        card, {.target = true, .hovered = true, .enabled = false, .destructive = true, .dropTarget = true}, {}, style
    );
    TEST_CHECK(card.style().fill == clearColor() && resolveColorSpec(idle) == palette.error);
    TEST_CHECK(card.style().border == palette.outlineVariant && card.style().borderWidth == Style::borderWidth);
    applyItemState(card, {.chosen = true, .hovered = true, .enabled = false});
    TEST_CHECK(card.style().fill == palette.primaryContainer && card.style().borderWidth == 0);
  }
} // namespace

int main() {
  Palette colors{};
  colors.primary = rgbHex(0xFF8800);
  colors.primaryContainer = rgbHex(0x443300);
  colors.onPrimaryContainer = rgbHex(0xFFCC88);
  colors.secondary = rgbHex(0xAABBCC);
  colors.hover = rgbHex(0x334455);
  colors.onHover = rgbHex(0xDDEEFF);
  colors.onSurface = rgbHex(0xEEEEEE);
  colors.onSurfaceVariant = rgbHex(0xAAAAAA);
  colors.surfaceContainerLow = rgbHex(0x222222);
  colors.outlineVariant = rgbHex(0x555555);
  colors.error = rgbHex(0xFF5555);
  colors.errorContainer = rgbHex(0x660000);
  colors.onErrorContainer = rgbHex(0xFFAAAA);
  setPalette(colors);
  mixedRow(colors);
  outlineHighlight();
  selection();
  disabledAndDestructive();
}
