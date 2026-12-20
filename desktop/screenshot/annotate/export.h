#pragma once

#include "screenshot/annotate/document.h"
#include "screenshot/captured_image.h"

#include <cairo.h>
#include <cstdint>
#include <vector>

namespace screenshot::annotate {

  // Straight-alpha RGBA -> cairo ARGB32 (premultiplied, device pixels). Caller destroys.
  [[nodiscard]] cairo_surface_t* toCairoSurface(const RgbaImage& image);

  // Background image plus annotations, cropped when the document carries a crop rect.
  // `logicalWidth`/`logicalHeight` describe the canvas the annotation coordinates live in;
  // the result keeps the background's native pixel resolution. Straight RGBA, ready for encodePng.
  RgbaImage
  composeExport(const RgbaImage& background, double logicalWidth, double logicalHeight, const Document& document);

  // Copies a device-pixel rect of a cairo ARGB32 surface into tightly packed straight RGBA.
  // The Image shader premultiplies its texels, so the premultiplication cairo applied is undone here.
  void
  copyArgb32RectToRgba(cairo_surface_t* source, int x, int y, int width, int height, std::vector<std::uint8_t>& out);

} // namespace screenshot::annotate
