#pragma once

#include "screenshot/annotate/document.h"

#include <cairo.h>

namespace screenshot::annotate {

  // Blurs the background under a Blur annotation's rect; nothing when `background` is not an image surface.
  void renderBlur(cairo_t* cr, const Annotation& annotation, cairo_surface_t* background, double scale);

  // Releases the single-entry blur cache. Called on overlay teardown so a frozen background
  // surface is not kept alive past the session that produced it.
  void clearBlurCache();

} // namespace screenshot::annotate
