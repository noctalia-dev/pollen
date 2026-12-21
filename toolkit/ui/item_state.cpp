#include "ui/item_state.h"

#include "ui/controls/box.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h" // IWYU pragma: keep
#include "ui/controls/label.h" // IWYU pragma: keep
#include "ui/style.h"

#include <optional>

namespace {
  auto itemHighlight = Style::ItemHighlight::Fill;
}

void Style::setItemHighlight(ItemHighlight highlight) { itemHighlight = highlight; }

template <class Surface>
  requires(std::same_as<Surface, Box> || std::same_as<Surface, Flex>)
ColorSpec applyItemState(Surface& surface, ItemState state, std::span<const ItemPart> parts, ItemStyle style) {
  const bool target = state.enabled && state.target;
  const bool hovered = state.enabled && state.hovered;
  const bool active = target || hovered;
  const bool outline = itemHighlight == Style::ItemHighlight::Outline && !state.destructive;
  std::optional<ColorRole> foreground;
  if (active && state.destructive) {
    surface.setFill(colorSpecFromRole(ColorRole::ErrorContainer));
    foreground = ColorRole::OnErrorContainer;
  } else if (state.chosen && style.choiceSurface == ChoiceSurface::Decoration) {
    surface.clearFill();
    foreground = ColorRole::OnPrimaryContainer;
  } else if (active && !outline) {
    surface.setFill(colorSpecFromRole(ColorRole::Hover));
    foreground = ColorRole::OnHover;
  } else if (state.chosen) {
    surface.setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
    foreground = ColorRole::OnPrimaryContainer;
  } else if (style.restFill == clearColorSpec()) {
    surface.clearFill();
  } else {
    surface.setFill(style.restFill);
  }

  if (state.enabled && state.dropTarget) {
    surface.setBorder(colorSpecFromRole(ColorRole::Primary), Style::focusRingWidth * style.scale);
  } else if (target) {
    surface.setBorder(focusRingColorSpec(), Style::focusRingWidth * style.scale);
  } else if (hovered && outline) {
    surface.setBorder(colorSpecFromRole(ColorRole::Hover), Style::borderWidth * style.scale);
  } else if (style.borderAtRest) {
    surface.setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth * style.scale);
  } else {
    surface.clearBorder();
  }

  for (const auto& part : parts) {
    std::visit(
        [&](auto* node) {
          if (node) {
            node->setColor(colorSpecFromRole(foreground.value_or(part.rest)));
          }
        },
        part.node
    );
  }
  return colorSpecFromRole(foreground.value_or(state.destructive ? ColorRole::Error : ColorRole::OnSurface));
}

template ColorSpec applyItemState(Box&, ItemState, std::span<const ItemPart>, ItemStyle);
template ColorSpec applyItemState(Flex&, ItemState, std::span<const ItemPart>, ItemStyle);
