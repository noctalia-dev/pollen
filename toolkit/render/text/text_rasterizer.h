#pragma once

#include "render/core/texture_handle.h"

#include <cstddef>
#include <vector>

// Forward declaration to avoid dragging Pango headers into every TU.
using PangoLayout = struct _PangoLayout;

class TextureManager;
struct Color;

namespace text {

  // A very tall text block can exceed the backend texture limit (typically
  // 4096 or 8192). We slice the Pango layout into N vertically-stacked tiles,
  // each its own texture sized within that limit. Drawing emits one quad per tile;
  // tiles abut on exact buffer-pixel boundaries so there is no visible seam.
  struct TextTile {
    TextureHandle texture;
    int pixelHeight = 0;  // raster pixels
    int pixelYOffset = 0; // from top of full layout, in raster pixels
  };

  // The caller owns the tile textures and unloads them.
  struct RasterizedText {
    std::vector<TextTile> tiles; // empty when there is nothing to draw or an upload failed
    int pixelWidth = 0;          // total raster surface pixel width
    float baselinePx = 0;        // baseline from top of full layout, in raster pixels
    float inkOffsetX = 0;        // raster px from surface left to logical text origin
    std::size_t bytes = 0;
    bool tinted = false; // true: alpha coverage, tint in shader; false: premul RGBA
  };

  // Render a layout into new textures. Requires the render context to be current.
  // When `tinted` is true, rasterizes as CAIRO_FORMAT_A8 and uploads alpha
  // coverage so the color is applied via u_tint at draw time. When false,
  // rasterizes as CAIRO_FORMAT_ARGB32 with `color` as the default ink for
  // color markup and COLR emoji content.
  RasterizedText rasterizeText(
      PangoLayout* layout, const Color& color, bool tinted, float codeRadiusScale, int maxTextureSize,
      TextureManager& textures
  );

} // namespace text
