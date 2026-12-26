#include "render/text/text_rasterizer.h"

#include "core/log.h"
#include "render/core/color.h"
#include "render/core/texture_manager.h"
#include "render/text/inline_code.h"

#include <algorithm>
#include <cairo.h>
#include <cstring>
#include <pango/pangocairo.h>
#include <utility>

namespace {

  constexpr Logger kLog("text");

  // Swap BGRA<->RGBA in place on a premultiplied ARGB32 Cairo surface buffer.
  void swizzleBgraToRgba(unsigned char* data, int width, int height, int stride) {
    for (int y = 0; y < height; ++y) {
      unsigned char* row = data + y * stride;
      for (int x = 0; x < width; ++x) {
        unsigned char* p = row + x * 4;
        std::swap(p[0], p[2]); // B <-> R; G and A unchanged
      }
    }
  }

} // namespace

namespace text {

  RasterizedText rasterizeText(
      PangoLayout* layout, const Color& color, bool tinted, float codeRadiusScale, int maxTextureSize,
      TextureManager& textures
  ) {
    RasterizedText out;
    out.tinted = tinted;
    // Pixel-sized surface: ceil the logical rect up.
    // For aligned multi-line text, Pango's logical rect is NOT anchored at x=0:
    // logical.x is the block's alignment offset within set_width (e.g. for
    // center-aligned text, logical.x = (set_width - widestLine) / 2). We use
    // logical.width as the surface width and subtract logical.x from each
    // per-line translation below so narrower lines stay centered relative to
    // the widest line within the tight surface.
    PangoRectangle inkLayout;
    PangoRectangle logicalLayout;
    pango_layout_get_extents(layout, &inkLayout, &logicalLayout);
    int pxWidth = (logicalLayout.width + PANGO_SCALE - 1) / PANGO_SCALE;
    int pxHeight = (logicalLayout.height + PANGO_SCALE - 1) / PANGO_SCALE;
    const int blockLeftPx = logicalLayout.x / PANGO_SCALE;

    // Expand surface when ink extends beyond logical bounds (e.g. Nerd Font icons).
    const int extraLeftPx = (std::max(0, logicalLayout.x - inkLayout.x) + PANGO_SCALE - 1) / PANGO_SCALE;
    const int extraRightPx =
        (std::max(0, (inkLayout.x + inkLayout.width) - (logicalLayout.x + logicalLayout.width)) + PANGO_SCALE - 1)
        / PANGO_SCALE;
    const int extraTopPx = (std::max(0, logicalLayout.y - inkLayout.y) + PANGO_SCALE - 1) / PANGO_SCALE;
    const int extraBottomPx =
        (std::max(0, (inkLayout.y + inkLayout.height) - (logicalLayout.y + logicalLayout.height)) + PANGO_SCALE - 1)
        / PANGO_SCALE;
    pxWidth += extraLeftPx + extraRightPx;
    pxHeight += extraTopPx + extraBottomPx;
    out.inkOffsetX = static_cast<float>(extraLeftPx);

    // Guard against zero-sized surfaces Cairo rejects.
    pxWidth = std::max(1, pxWidth);
    pxHeight = std::max(1, pxHeight);

    // Baseline from top of layout, in raster pixels (shifted by any ink overhang
    // above). Integer division to match the row the line is actually drawn at
    // (the per-line translate below uses the same floored baseline), so draw()'s
    // quad placement and the rasterized ink agree even when Pango reports a
    // fractional baseline (hint metrics off).
    const int baselinePango = pango_layout_get_baseline(layout);
    out.baselinePx = static_cast<float>(baselinePango / PANGO_SCALE + extraTopPx);

    // Width > the backend texture limit is rare (would need a single line wider
    // than the max). We clip rather than horizontally tile; horizontal tiling
    // would mean splitting glyphs across textures.
    if (pxWidth > maxTextureSize) {
      kLog.warn("text width {}px exceeds backend texture limit {}; clipping", pxWidth, maxTextureSize);
      pxWidth = maxTextureSize;
    }

    out.pixelWidth = pxWidth;

    // For very tall layouts we can't fit everything in one texture, so we split
    // the layout along line boundaries into tiles each ≤ maxTextureSize tall. We walk
    // the layout's lines once via PangoLayoutIter, assign each line to a tile,
    // then rasterize each tile by drawing only its own lines (via
    // pango_cairo_show_layout_line at the line's local y). Drawing per-line
    // avoids any Pango/Cairo heuristic that might drop draws when the whole
    // layout is translated far off-surface.
    struct LineSlot {
      PangoLayoutLine* line = nullptr;
      int xLeftPx = 0;    // alignment offset of this line within the layout (pixels)
      int yTopPx = 0;     // top of line in full-layout raster pixels
      int baselinePx = 0; // baseline of line in full-layout raster pixels
      int bottomPx = 0;   // bottom of line in full-layout raster pixels
    };
    struct TilePlan {
      int yTopPx = 0;
      int heightPx = 0;
      std::vector<LineSlot> lines;
    };

    std::vector<TilePlan> plan;
    {
      TilePlan current;
      current.yTopPx = 0;

      PangoLayoutIter* iter = pango_layout_get_iter(layout);
      do {
        PangoRectangle logical;
        pango_layout_iter_get_line_extents(iter, nullptr, &logical);
        const int lineTopPx = logical.y / PANGO_SCALE + extraTopPx;
        const int lineBottomPx = (logical.y + logical.height + PANGO_SCALE - 1) / PANGO_SCALE + extraTopPx;
        const int lineBaselinePx = pango_layout_iter_get_baseline(iter) / PANGO_SCALE + extraTopPx;

        // If adding this line would push the current tile past maxTextureSize, close
        // the current tile and start a new one at this line's top.
        if (!current.lines.empty() && (lineBottomPx - current.yTopPx) > maxTextureSize) {
          plan.push_back(std::move(current));
          current = TilePlan{};
          current.yTopPx = lineTopPx;
        }

        LineSlot slot;
        slot.line = pango_layout_iter_get_line_readonly(iter);
        slot.xLeftPx = logical.x / PANGO_SCALE;
        slot.yTopPx = lineTopPx;
        slot.baselinePx = lineBaselinePx;
        slot.bottomPx = lineBottomPx;
        current.lines.push_back(slot);
      } while (pango_layout_iter_next_line(iter));
      pango_layout_iter_free(iter);

      if (!current.lines.empty()) {
        plan.push_back(std::move(current));
      }
    }

    // Each tile's heightPx reaches down to either the next tile's top or to
    // pxHeight (for the last tile), guaranteeing tiles abut on exact pixel
    // boundaries with no seams and that the last tile includes descenders.
    for (std::size_t i = 0; i < plan.size(); ++i) {
      const int nextTop = (i + 1 < plan.size()) ? plan[i + 1].yTopPx : pxHeight;
      plan[i].heightPx = std::max(1, nextTop - plan[i].yTopPx);
    }

    if (plan.empty()) {
      // Nothing to render (empty layout). Leave out.tiles empty.
      return out;
    }

    // Rasterize each planned tile.
    // Tinted path: CAIRO_FORMAT_A8 coverage mask, 1 byte/pixel alpha upload,
    // color applied in shader (u_tint). Color-independent → one cache entry per
    // string serves every color animation state.
    // Untinted path: CAIRO_FORMAT_ARGB32 with `color` baked in, BGRA->RGBA
    // swizzle, RGBA upload. Used for color markup and COLR color emoji.
    const int bytesPerPixel = tinted ? 1 : 4;
    const int tightRowBytes = pxWidth * bytesPerPixel;
    const auto codeRanges = inlineCodeRanges(layout);
    std::vector<unsigned char> tight;

    for (const auto& tilePlan : plan) {
      const int tileH = tilePlan.heightPx;

      const cairo_format_t fmt = tinted ? CAIRO_FORMAT_A8 : CAIRO_FORMAT_ARGB32;
      cairo_surface_t* surface = cairo_image_surface_create(fmt, pxWidth, tileH);
      cairo_t* cr = cairo_create(surface);
      cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
      cairo_paint(cr);
      cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
      if (tinted) {
        // A8: rgb ignored, opaque alpha so show_glyphs writes coverage = 1.
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 1.0);
      } else {
        cairo_set_source_rgba(cr, color.r, color.g, color.b, color.a);
      }

      for (const auto& ls : tilePlan.lines) {
        drawInlineCodeBackgrounds(
            cr, ls.line, codeRanges, color, extraLeftPx - blockLeftPx, ls.yTopPx - tilePlan.yTopPx,
            ls.bottomPx - ls.yTopPx, codeRadiusScale
        );
      }

      // Draw only this tile's lines. show_layout_line draws at the current
      // device origin placing the line's BASELINE at y=0, so move the device
      // origin to the line's baseline within the tile.
      for (const auto& ls : tilePlan.lines) {
        const auto baselineInTile = static_cast<double>(ls.baselinePx - tilePlan.yTopPx);
        cairo_save(cr);
        cairo_translate(cr, static_cast<double>(ls.xLeftPx - blockLeftPx + extraLeftPx), baselineInTile);
        pango_cairo_show_layout_line(cr, ls.line);
        cairo_restore(cr);
      }

      cairo_destroy(cr);
      cairo_surface_flush(surface);

      const int stride = cairo_image_surface_get_stride(surface);
      unsigned char* data = cairo_image_surface_get_data(surface);
      if (!tinted) {
        swizzleBgraToRgba(data, pxWidth, tileH, stride);
      }

      // Repack tightly because the backend upload path expects contiguous rows.
      tight.resize(static_cast<std::size_t>(tightRowBytes) * static_cast<std::size_t>(tileH));
      for (int y = 0; y < tileH; ++y) {
        std::memcpy(tight.data() + y * tightRowBytes, data + y * stride, static_cast<std::size_t>(tightRowBytes));
      }
      cairo_surface_destroy(surface);

      TextureHandle texture = textures.loadFromPixels(
          tight.data(), pxWidth, tileH, tinted ? TextureDataFormat::Alpha : TextureDataFormat::Rgba,
          TextureFilter::Linear
      );
      if (texture.id == 0) {
        for (auto& tile : out.tiles) {
          textures.unload(tile.texture);
        }
        out.tiles.clear();
        out.bytes = 0;
        return out;
      }

      out.tiles.push_back({.texture = texture, .pixelHeight = tileH, .pixelYOffset = tilePlan.yTopPx});
      out.bytes += static_cast<std::size_t>(tightRowBytes) * static_cast<std::size_t>(tileH);
    }

    return out;
  }

} // namespace text
