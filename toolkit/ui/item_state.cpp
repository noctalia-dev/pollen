#include "ui/item_state.h"

#include "ui/controls/box.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h" // IWYU pragma: keep
#include "ui/controls/label.h" // IWYU pragma: keep
#include "ui/style.h"

template <class Surface>
  requires(std::same_as<Surface, Box> || std::same_as<Surface, Flex>)
ColorSpec applyItemState(Surface& surface, ItemState state, std::span<const ItemPart> parts, ItemStyle style) {
  const bool target = state.enabled && state.target;
  const auto phase = state.enabled ? interaction(target || state.hovered, state.pressed) : Interaction::Rest;
  const bool danger = state.destructive && phase != Interaction::Rest;
  const bool decorated = state.chosen && style.choiceSurface == ChoiceSurface::Decoration;
  if (danger) {
    surface.setFill(interactionFill(colorSpecFromRole(ColorRole::ErrorContainer), phase, ColorRole::OnErrorContainer));
  } else if (decorated) {
    surface.clearFill();
  } else if (state.chosen) {
    surface.setFill(selectionFill(phase));
  } else if (phase == Interaction::Rest && style.restFill == clearColorSpec()) {
    surface.clearFill();
  } else {
    surface.setFill(interactionFill(style.restFill, phase));
  }

  if (state.enabled && state.dropTarget) {
    surface.setBorder(colorSpecFromRole(ColorRole::Primary), Style::focusRingWidth * style.scale);
  } else if (target) {
    surface.setBorder(focusRingColorSpec(), Style::focusRingWidth * style.scale);
  } else if (style.borderAtRest) {
    surface.setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth * style.scale);
  } else {
    surface.clearBorder();
  }

  const auto foreground = [&](ColorRole rest) {
    if (danger) {
      return colorSpecFromRole(ColorRole::OnErrorContainer);
    }
    if (decorated) {
      return colorSpecFromRole(ColorRole::OnPrimaryContainer);
    }
    if (state.chosen) {
      return colorSpecFromRole(ColorRole::OnSurface);
    }
    auto color = colorSpecFromRole(rest);
    if (rest == ColorRole::OnSurfaceVariant && phase != Interaction::Rest) {
      color.tintAmount = phase == Interaction::Press ? 1.0F : 0.38F;
    }
    return color;
  };
  for (const auto& part : parts) {
    std::visit(
        [&](auto* node) {
          if (node) {
            node->setColor(foreground(part.rest));
          }
        },
        part.node
    );
  }
  return foreground(state.destructive ? ColorRole::Error : ColorRole::OnSurface);
}

template ColorSpec applyItemState(Box&, ItemState, std::span<const ItemPart>, ItemStyle);
template ColorSpec applyItemState(Flex&, ItemState, std::span<const ItemPart>, ItemStyle);
