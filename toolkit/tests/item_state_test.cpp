#include "render/scene/glyph_node.h"
#include "render/scene/image_node.h"
#include "render/scene/rect_node.h"
#include "render/scene/text_node.h"
#include "tests/test_check.h"
#include "ui/builders.h"
#include "ui/controls/keybind_recorder.h"
#include "ui/controls/scrollbar.h"
#include "ui/item_state.h"

#include <memory>
#include <vector>

namespace {
  // Content behind a disabled button must not show through it.
  void disabledButtonsStayOpaque(const Palette& colors) {
    auto primary = ui::button({.text = "Play", .enabled = false, .variant = ButtonVariant::Primary});
    auto ghost = ui::button({.text = "Next", .enabled = false, .variant = ButtonVariant::Ghost});
    const auto fill = [](const Button& button) {
      return dynamic_cast<const RectNode&>(*button.children().front()).style().fill;
    };
    TEST_CHECK(fill(*primary) == lerpColor(colors.primary, colors.surface, 1.0F - Style::disabledAlpha));
    TEST_CHECK(ghost->label()->color() == lerpColor(colors.onSurface, colors.surface, 1.0F - Style::disabledAlpha));
    TEST_CHECK(fill(*ghost).a == 0.0F);
    ghost->setSelected(true);
    TEST_CHECK(fill(*ghost).a == 1.0F && ghost->label()->color().a == 1.0F);
  }

  // Off tracks are neutral already, so disabled must differ by more than a fade.
  void disabledTogglesAreHollow(const Palette& colors) {
    for (const bool checked : {false, true}) {
      auto toggle = ui::toggle({.checked = checked, .enabled = false});
      std::vector<const RectNode*> rects;
      for (const auto& child : toggle->children()) {
        if (const auto* rect = dynamic_cast<const RectNode*>(child.get())) {
          rects.push_back(rect);
        }
      }
      TEST_CHECK(rects.size() == 2);
      const auto& track = rects.front()->style();
      const auto& thumb = rects.back()->style();
      const Color& accent = checked ? colors.primary : colors.outlineVariant;
      const Color faded = lerpColor(accent, colors.surface, 1.0F - Style::disabledAlpha);
      TEST_CHECK(track.fill.a == 0.0F && track.border == faded && thumb.fill == faded);
      toggle->setEnabled(true);
      TEST_CHECK(track.fill == accent && thumb.fill == colors.onPrimary);
    }
  }

  void checkOpaque(const Node& node) {
    const auto solid = [](const Color& color) { return color.a == 0.0F || color.a == 1.0F; };
    TEST_CHECK(node.opacity() == 1.0F);
    if (const auto* rect = dynamic_cast<const RectNode*>(&node)) {
      TEST_CHECK(solid(rect->style().fill) && solid(rect->style().border));
    } else if (const auto* text = dynamic_cast<const TextNode*>(&node)) {
      TEST_CHECK(solid(text->color()));
    } else if (const auto* glyph = dynamic_cast<const GlyphNode*>(&node)) {
      TEST_CHECK(solid(glyph->color()));
    }
    for (const auto& child : node.children()) {
      checkOpaque(*child);
    }
  }

  void collectRadii(const Node& node, std::vector<float>& radii) {
    if (const auto* rect = dynamic_cast<const RectNode*>(&node)) {
      radii.push_back(rect->style().radius.tl);
    }
    for (const auto& child : node.children()) {
      collectRadii(*child, radii);
    }
  }

  void controlsFollowRounding() {
    // Change the scale on existing controls, including their separate tracks and thumbs.
    auto slider = ui::slider({});
    auto range = ui::rangeSlider({});
    auto toggle = ui::toggle({});
    Scrollbar scroll;
    auto cleared = ui::row({.styleRadius = Style::radiusLg});
    cleared->clearRadius();
    const auto radii = [&] {
      std::vector<float> result;
      collectRadii(*slider, result);
      collectRadii(*range, result);
      collectRadii(*toggle, result);
      collectRadii(scroll, result);
      return result;
    };
    const auto base = radii();
    // Slider (3), range slider (4), toggle (2) and scrollbar (2).
    TEST_CHECK(base.size() == 11);
    for (const float scale : {0.0F, 0.5F, 2.0F, 1.0F}) {
      Style::setCornerRadiusScale(scale);
      TEST_CHECK(dynamic_cast<const RectNode&>(*cleared->children().front()).style().radius == Radii{});
      const auto scaled = radii();
      TEST_CHECK(scaled.size() == base.size());
      for (std::size_t i = 0; i < base.size(); ++i) {
        TEST_CHECK(base[i] > 0.0F);
        TEST_NEAR(scaled[i], base[i] * scale, 0.001F);
      }
    }
  }

  void disabledControlsStayOpaque(const Palette& colors) {
    const auto faded = [&](const Color& color) {
      return lerpColor(color, colors.surface, 1.0F - Style::disabledAlpha);
    };
    auto checkbox = ui::checkbox({.checked = true, .enabled = false});
    auto radio = ui::radioButton({.checked = true, .enabled = false});
    auto toggle = ui::toggle({.checked = true, .enabled = false});
    TEST_CHECK(dynamic_cast<const Box&>(*checkbox->children().front()).style().fill == faded(colors.primary));
    TEST_CHECK(dynamic_cast<const Box&>(*radio->children().front()).style().fill == faded(colors.primary));
    checkOpaque(*checkbox);
    checkOpaque(*radio);
    checkOpaque(*toggle);
    checkOpaque(*ui::slider({.enabled = false}));
    checkOpaque(*ui::slider({.enabled = false, .configure = [](Slider& slider) { slider.setFilled(1.0F); }}));
    checkOpaque(*ui::rangeSlider({.enabled = false}));
    checkOpaque(*ui::select({.placeholder = "Pick", .enabled = false}));
    checkOpaque(*ui::input({.placeholder = "Name"}));
    checkOpaque(*ui::input({.value = "Name", .enabled = false}));
    KeybindRecorder recorder;
    recorder.setEnabled(false);
    checkOpaque(recorder);

    auto group = ui::segmented({.options = std::vector<ui::SegmentedOption>{{.label = "A"}, {.label = "B"}}});
    group->setEnabled(false);
    checkOpaque(*group);
    const auto& track = dynamic_cast<const RectNode&>(*group->children().front()).style();
    TEST_CHECK(track.fill == faded(colors.surfaceContainerHigh));
  }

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

    const auto hover = [&] { return lerpColor(colors.surfaceContainerLow, colors.onSurface, 0.1F); };
    Box cursor;
    applyItemState(cursor, {.target = true}, {}, style);
    const auto icon = applyItemState(*row, {.hovered = true}, parts, style);
    TEST_CHECK(cursor.style().fill == hover() && background.fill == cursor.style().fill);
    TEST_CHECK(cursor.style().border == colors.secondary && background.borderWidth == 0);
    TEST_NEAR(cursor.style().borderWidth, Style::focusRingWidth * style.scale, 0.001F);
    TEST_CHECK(
        title->color() == colors.onSurface
        && detail->color() == lerpColor(colors.onSurfaceVariant, colors.onSurface, 0.38F)
    );
    TEST_CHECK(glyph.color() == colors.primary && resolveColorSpec(icon) == title->color());
    TEST_CHECK(swatch->style().fill == sample && thumbnail->tint() == sample);
    TEST_CHECK(action->label()->color() == buttonColor);

    // Theme changes must not require a new pointer event or a slot rebind.
    colors.surfaceContainerLow = rgbHex(0xBBEEFF);
    colors.onSurface = rgbHex(0x001122);
    setPalette(colors);
    TEST_CHECK(background.fill == hover() && title->color() == colors.onSurface);
    TEST_CHECK(glyph.color() == colors.primary && resolveColorSpec(icon) == colors.onSurface);

    applyItemState(*row, {.target = true, .hovered = true}, parts, style);
    TEST_CHECK(background.fill == hover() && background.border == colors.secondary);
    applyItemState(*row, {.target = true, .dropTarget = true}, parts, style);
    TEST_CHECK(background.border == colors.primary);
    TEST_NEAR(background.borderWidth, Style::focusRingWidth * style.scale, 0.001F);
    applyItemState(*row, {}, parts, style);
    TEST_CHECK(background.fill == colors.surfaceContainerLow && background.borderWidth == 0);
    TEST_CHECK(title->color() == colors.onSurface && detail->color() == colors.onSurfaceVariant);
    TEST_CHECK(glyph.color() == colors.primary);
  }

  void cardStates() {
    Box card;
    const auto outline = colorSpecFromRole(ColorRole::OutlineVariant, 0.25F);
    const ItemStyle style{.restFill = colorSpecFromRole(ColorRole::SurfaceContainerLow), .restBorder = outline};
    const auto ink = applyItemState(card, {.hovered = true}, {}, style);
    TEST_CHECK(resolveColorSpec(ink) == palette.onSurface);
    TEST_CHECK(card.style().fill == lerpColor(palette.surfaceContainerLow, palette.onSurface, 0.10F));
    TEST_CHECK(card.style().border == resolveColorSpec(outline) && card.style().borderWidth == Style::borderWidth);
    applyItemState(card, {.hovered = true, .pressed = true}, {}, style);
    TEST_CHECK(card.style().fill == lerpColor(palette.surfaceContainerLow, palette.onSurface, 0.16F));
    applyItemState(card, {.chosen = true, .target = true, .hovered = true}, {}, style);
    TEST_CHECK(
        card.style().border == palette.secondary
        && card.style().fill == lerpColor(palette.surface, palette.primary, 0.28F)
    );
    applyItemState(card, {.chosen = true, .pressed = true}, {}, style);
    TEST_CHECK(card.style().fill == lerpColor(palette.surface, palette.primary, 0.35F));
    applyItemState(card, {}, {}, style);
    TEST_CHECK(card.style().border == resolveColorSpec(outline) && card.style().fill == palette.surfaceContainerLow);
  }

  void selection() {
    Box decoration;
    decoration.setFill(selectionFill());
    auto* first = static_cast<Box*>(decoration.addChild(std::make_unique<Box>()));
    auto* second = static_cast<Box*>(decoration.addChild(std::make_unique<Box>()));
    const ItemStyle shared{.choiceSurface = ChoiceSurface::Decoration};
    const auto icon = applyItemState(*first, {.chosen = true, .target = true}, {}, shared);
    const auto other = applyItemState(*second, {.chosen = true, .hovered = true}, {}, shared);
    TEST_CHECK(first->style().fill == clearColor() && second->style().fill == clearColor());
    TEST_CHECK(icon == other && resolveColorSpec(icon) == palette.onSurface);
    TEST_CHECK(first->style().border == palette.secondary && first->style().borderWidth == Style::focusRingWidth);
    TEST_CHECK(second->style().borderWidth == 0);

    Box outside;
    applyItemState(*first, {.chosen = true}, {}, shared);
    applyItemState(outside, {.target = true}, {}, shared);
    TEST_CHECK(first->style().fill == clearColor() && first->style().borderWidth == 0);
    TEST_CHECK(
        outside.style().fill == lerpColor(clearColor(), palette.onSurface, 0.1F)
        && outside.style().border == palette.secondary
    );
    applyItemState(*second, {.chosen = true});
    TEST_CHECK(
        second->style().fill == lerpColor(palette.surface, palette.primary, 0.2F) && second->style().borderWidth == 0
    );
    applyItemState(*second, {.chosen = true, .target = true, .hovered = true});
    TEST_CHECK(
        second->style().fill == lerpColor(palette.surface, palette.primary, 0.28F)
        && second->style().border == palette.secondary
    );
    applyItemState(*second, {});
    TEST_CHECK(second->style().fill == clearColor() && second->style().borderWidth == 0);
  }

  void disabledAndDestructive() {
    Box card;
    const ItemStyle style{.restBorder = colorSpecFromRole(ColorRole::OutlineVariant)};
    const auto warning = applyItemState(card, {.hovered = true, .destructive = true}, {}, style);
    TEST_CHECK(
        card.style().fill == lerpColor(palette.errorContainer, palette.onErrorContainer, 0.1F)
        && resolveColorSpec(warning) == palette.onErrorContainer
    );
    const auto idle = applyItemState(
        card, {.target = true, .hovered = true, .enabled = false, .destructive = true, .dropTarget = true}, {}, style
    );
    TEST_CHECK(card.style().fill == clearColor() && resolveColorSpec(idle) == palette.error);
    TEST_CHECK(card.style().border == palette.outlineVariant && card.style().borderWidth == Style::borderWidth);
    applyItemState(card, {.chosen = true, .hovered = true, .enabled = false});
    TEST_CHECK(card.style().fill == lerpColor(palette.surface, palette.primary, 0.2F) && card.style().borderWidth == 0);
  }
} // namespace

int main() {
  Palette colors{};
  colors.primary = rgbHex(0xFF8800);
  colors.primaryContainer = rgbHex(0x443300);
  colors.onPrimaryContainer = rgbHex(0xFFCC88);
  colors.secondary = rgbHex(0xAABBCC);
  colors.surface = rgbHex(0x191724);
  colors.onSurface = rgbHex(0xEEEEEE);
  colors.onSurfaceVariant = rgbHex(0xAAAAAA);
  colors.surfaceContainerLow = rgbHex(0x222222);
  colors.surfaceContainerHigh = rgbHex(0x383838);
  colors.outlineVariant = rgbHex(0x555555);
  colors.error = rgbHex(0xFF5555);
  colors.errorContainer = rgbHex(0x660000);
  colors.onErrorContainer = rgbHex(0xFFAAAA);
  setPalette(colors);
  controlsFollowRounding();
  disabledButtonsStayOpaque(colors);
  disabledTogglesAreHollow(colors);
  disabledControlsStayOpaque(colors);
  mixedRow(colors);
  cardStates();
  TEST_CHECK(!colorRoleFromToken("hover") && !colorRoleFromToken("on_hover"));
  selection();
  disabledAndDestructive();
}
