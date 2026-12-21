#pragma once

#include "ui/surface_shadow.h"

#include <cstdint>

class Box;
class Node;
class PopupSurface;

namespace popup_chrome {
  std::uint32_t extent(float value) noexcept;
  void setShadow(PopupSurface& surface, const ShadowStyle& shadow, float radius, float opacity = 1.0F);

  // Rounded popup card background at the fixed content rect. Hosts that scroll a
  // ContextMenuControl draw the card here so its corners stay pinned to the viewport
  // instead of scrolling away with the rows.
  Box* addCardBackground(Node& parent, float contentScale);

} // namespace popup_chrome
