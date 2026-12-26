#pragma once

#include "ui/palette.h"

#include <concepts>
#include <optional>
#include <span>
#include <variant>

class Box;
class Flex;
class Glyph;
class Label;

struct ItemState {
  bool chosen = false; // A saved choice or member of a selection.
  bool target = false; // The navigation cursor or visible keyboard focus.
  bool hovered = false;
  bool pressed = false;
  bool enabled = true;
  bool destructive = false;
  bool dropTarget = false;

  bool operator==(const ItemState&) const = default;
};

// A grid decoration can paint one continuous selectionFill() behind several chosen items.
enum class ChoiceSurface { Item, Decoration };

struct ItemStyle {
  ColorSpec restFill = clearColorSpec();
  std::optional<ColorSpec> restBorder;
  float scale = 1.0F;
  ChoiceSurface choiceSurface = ChoiceSurface::Item;
};

// Bind only content drawn directly on the item, not images or nested controls.
struct ItemPart {
  std::variant<Label*, Glyph*> node;
  ColorRole rest = ColorRole::OnSurface;
};

// Replaces the entire previous state, including on recycled items. Returns the
// foreground for custom content such as a symbolic icon.
template <class Surface>
  requires(std::same_as<Surface, Box> || std::same_as<Surface, Flex>)
ColorSpec applyItemState(Surface& surface, ItemState state, std::span<const ItemPart> parts = {}, ItemStyle style = {});
