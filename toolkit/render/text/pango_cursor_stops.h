#pragma once

#include <cstddef>
#include <pango/pango.h>
#include <vector>

namespace text {

  // Collect logical x positions for a complete line of left-to-right text.
  // On failure the caller discards any partial result and uses Pango's strong carets.
  bool trySingleLineCursorStops(
      PangoLayout* layout, const std::vector<std::size_t>& offsets, float unit, std::vector<float>& stops
  );

} // namespace text
