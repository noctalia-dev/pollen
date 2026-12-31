#pragma once

#include "shell/wayland/layer_surface.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/style.h"
#include "xdg-shell-client-protocol.h"

#include <cstdint>

inline ContextMenuPopupPlacement barMenuPlacement(std::uint32_t anchors) {
  constexpr auto gap = static_cast<std::int32_t>(Style::spaceMd);
  if (!(anchors & LayerShellAnchor::Top)) {
    return {XDG_POSITIONER_ANCHOR_TOP, XDG_POSITIONER_GRAVITY_TOP, 0, -gap};
  }
  if (!(anchors & LayerShellAnchor::Left)) {
    return {XDG_POSITIONER_ANCHOR_LEFT, XDG_POSITIONER_GRAVITY_LEFT, -gap, 0};
  }
  if (!(anchors & LayerShellAnchor::Right)) {
    return {XDG_POSITIONER_ANCHOR_RIGHT, XDG_POSITIONER_GRAVITY_RIGHT, gap, 0};
  }
  return {XDG_POSITIONER_ANCHOR_BOTTOM, XDG_POSITIONER_GRAVITY_BOTTOM, 0, gap};
}
