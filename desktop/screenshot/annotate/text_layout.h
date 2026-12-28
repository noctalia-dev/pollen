#pragma once

#include "screenshot/annotate/document.h"

#include <cstddef>
#include <optional>
#include <pango/pangocairo.h>

namespace screenshot::annotate {

  struct TextMetrics {
    double left = 0.0; // relative to the anchor x
    double top = 0.0;  // relative to the anchor y (baseline), negative above it
    double width = 0.0;
    double height = 0.0;
    double caretX = 0.0; // strong cursor, relative to the anchor x
    bool rtl = false;
  };

  // The one-paragraph layout of `annotation` for drawing on `cr`. The caller owns it (g_object_unref).
  PangoLayout* newTextLayout(cairo_t* cr, const Annotation& annotation);

  // Memoized metrics of a Text annotation, with the caret at a UTF-8 byte offset (default: end).
  TextMetrics textMetrics(const Annotation& annotation, std::optional<std::size_t> cursor = std::nullopt);

  // Logical extents of a Text annotation: x/y are the top-left, the first baseline sits at
  // annotation.points[0].y, and annotation.points[0].x is the paragraph's start edge (the left
  // edge of left-to-right text, the right edge of right-to-left text).
  AnnotationRect measureText(const Annotation& annotation);

  // Edit caret at a UTF-8 byte offset, defaulting to the end of a Text annotation.
  AnnotationRect
  measureTextCaret(const Annotation& annotation, double caretWidth, std::optional<std::size_t> cursor = std::nullopt);

} // namespace screenshot::annotate
