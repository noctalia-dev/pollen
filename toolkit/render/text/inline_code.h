#pragma once

#include <cairo.h>
#include <pango/pango.h>
#include <utility>
#include <vector>

struct Color;

// Markup `<tt>` runs render as inline code: monospace on a rounded tint of the text color, padded on both sides.
// The padding is a word joiner shaped to the pad width at each end, so it is part of the layout (measurement,
// wrapping) and never separates from the code.
namespace text {

  // Inserts the padding around every inline code run of a layout whose markup was just set.
  void padInlineCode(PangoLayout* layout, float fontSizePx, const char* monospace);

  // Byte ranges of the padded inline code runs, edges included.
  std::vector<std::pair<int, int>> inlineCodeRanges(PangoLayout* layout);

  // Fills the backgrounds of the parts of `ranges` on `line`. Pixel positions are relative to the surface:
  // `layoutLeftPx` is where the layout's x = 0 falls, `topPx` and `heightPx` span the line.
  void drawInlineCodeBackgrounds(
      cairo_t* cr, PangoLayoutLine* line, const std::vector<std::pair<int, int>>& ranges, const Color& ink,
      int layoutLeftPx, int topPx, int heightPx, float radiusScale
  );

} // namespace text
