#pragma once

#include "render/text/font_family.h"
#include "render/text/text_font.h"

#include <pango/pango.h>

// The one place that sets up Pango fonts. Everything that lays out text builds on these.
namespace text {

  // The calling thread's shared font map, up to date with registerFontFile(). Borrowed.
  PangoFontMap* fontMap();

  // A context on fontMap() with grayscale antialiasing. The caller owns it (g_object_unref).
  PangoContext* newFontContext();

  // `font` at `pixels` raster pixels; font.size is ignored. An empty family and the "monospace" alias
  // select from `families`. The caller owns it (pango_font_description_free).
  PangoFontDescription* newFontDescription(const TextFont& font, const FontFamilies& families, double pixels);

} // namespace text
