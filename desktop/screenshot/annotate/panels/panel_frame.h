#pragma once

#include "screenshot/annotate/tools.h"
#include "ui/controls/button.h"
#include "ui/palette.h"

#include <functional>
#include <memory>

class Flex;
class Node;

namespace screenshot::annotate {

  // Panels and the toolbar keep this far from the output edges.
  inline constexpr float kAnnotationPanelEdgeMargin = 4.0F;

  // Translucent surface fill shared by the toolbar and its panels.
  ColorSpec annotationPanelFill();

  // A swatch-colored button face, shared by the stroke panel swatches and the toolbar's stroke button.
  Button::ButtonPalette annotationSwatchPalette(const AnnotationColor& color);

  // Shows or hides a node together with its layout slot. Returns true when that changed, so the
  // caller knows to re-lay its row.
  bool showAnnotationNode(Node* node, bool visible);

  // Places `panel` with its left edge at `x`, toward whichever side of the toolbar has more room,
  // clamped onto the output.
  void placeAnnotationPanel(Flex& panel, const Flex& toolbar, float x, float surfaceWidth, float surfaceHeight);

  // Drops `panel` from its toolbar button, centered on it.
  void placePopover(Flex* panel, const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight);

  // The hidden translucent row the zoom and capture popovers are built on.
  std::unique_ptr<Flex> popoverRow();

  void addGhostButton(Flex& panel, const char* glyph, const char* tooltipKey, std::function<void()> onClick);

} // namespace screenshot::annotate
