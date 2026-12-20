#pragma once

#include "screenshot/annotate/document.h"

#include <cairo.h>
#include <optional>
#include <span>

namespace screenshot::annotate {

  // Draws one annotation in canvas-logical coordinates; the caller has already applied
  // cairo_scale(scale, scale). `background` is the frozen or captured image as a cairo ARGB32
  // surface in device pixels at the same scale, or nullptr (live mode, where Blur draws nothing).
  void renderAnnotation(cairo_t* cr, const Annotation& annotation, cairo_surface_t* background, double scale);
  void renderAnnotations(
      cairo_t* cr, std::span<const Annotation> annotations, cairo_surface_t* background, double scale,
      std::optional<std::size_t> skipIndex = std::nullopt
  );

} // namespace screenshot::annotate
