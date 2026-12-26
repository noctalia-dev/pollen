#include "render/text/cairo_text_renderer.h"

#include "core/log.h"
#include "render/backend/render_backend.h"
#include "render/core/render_math.h"
#include "render/core/texture_manager.h"
#include "render/text/font_registry.h"
#include "render/text/font_weight_catalog.h"
#include "render/text/inline_code.h"
#include "render/text/pango_cursor_stops.h"
#include "ui/style.h"

#include <algorithm>
#include <bit>
#include <cairo.h>
#include <cmath>
#include <fontconfig/fontconfig.h>
#include <functional>
#include <hb-ot.h>
#include <limits>
#include <pango/pango-attributes.h>
#include <pango/pangocairo.h>
#include <pango/pangofc-fontmap.h>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog("text");

  void compactMiddleEllipsis(PangoLayout* layout) {
    if (!pango_layout_is_ellipsized(layout) || pango_layout_get_line_count(layout) != 1) {
      return;
    }
    const bool roundPositions = pango_context_get_round_glyph_positions(pango_layout_get_context(layout));
    int padding = 0;
    const auto* line = pango_layout_get_line_readonly(layout, 0);
    for (auto* node = line->runs; node != nullptr; node = node->next) {
      const auto* run = static_cast<const PangoGlyphItem*>(node->data);
      if ((run->item->analysis.flags & PANGO_ANALYSIS_FLAG_IS_ELLIPSIS) == 0 || run->item->analysis.font == nullptr) {
        continue;
      }
      // Use the same advances as shaping. Hinted glyph extents can differ by
      // a pixel from the ellipsis advance in variable fonts.
      auto* font = pango_font_get_hb_font(run->item->analysis.font);
      if (font == nullptr) {
        continue;
      }
      std::int64_t naturalWidth = 0;
      for (int i = 0; i < run->glyphs->num_glyphs; ++i) {
        const auto advance = hb_font_get_glyph_h_advance(font, run->glyphs->glyphs[i].glyph);
        naturalWidth += roundPositions ? PANGO_UNITS_ROUND(advance) : advance;
      }
      const int paddedWidth = pango_glyph_string_get_width(run->glyphs);
      if (naturalWidth >= 0 && naturalWidth < paddedWidth) {
        padding += paddedWidth - static_cast<int>(naturalWidth);
      }
    }
    const int width = pango_layout_get_width(layout);
    if (padding > 0 && padding < width) {
      // Pango stretches the ellipsis to the requested width after dropping whole
      // clusters. Re-layout at the retained text's natural width, preserving
      // Pango's Unicode shaping.
      pango_layout_set_width(layout, width - padding);
    }
  }

  inline std::uint32_t floatKey(float value) { return std::bit_cast<std::uint32_t>(std::max(0.0F, value)); }

  // Fixed salt seeded into the text cache key hash. Most keys share identical
  // text/family and differ only in the small integral fields (size, scale,
  // maxLines), whose std::hash is near-identity and clusters adjacent buckets;
  // seeding from a non-trivial constant decorrelates the low bits.
  constexpr std::uint64_t kTextHashSalt = 0x7E4B2A9C5D3F8161ULL;

  std::uint64_t hashFont(const TextFont& font) {
    std::uint64_t seed = std::hash<std::string>{}(font.family);
    hashCombine(seed, std::hash<float>{}(font.size));
    hashCombine(seed, std::hash<int>{}(static_cast<int>(font.weight)));
    hashCombine(seed, std::hash<bool>{}(font.italic));
    hashCombine(seed, std::hash<std::string>{}(font.features));
    return seed;
  }

  // `font` with its effective logical size, as cache keys store it.
  TextFont keyFont(const TextFont& font, float textScale) {
    TextFont key = font;
    key.size = std::max(0.0F, font.size * textScale);
    return key;
  }

  float rasterFontSize(TextRasterScale scale, const TextFont& font) {
    return std::max(1.0F, font.size * scale.text * scale.content);
  }

  // Pack rgb into the top 24 bits; alpha is always forced to 0xFF so that
  // opacity animations on a mixed-content string (the RGBA emoji path) reuse
  // the same cache entry; the caller's alpha is applied at draw time via
  // u_opacity instead of being baked into the raster.
  std::uint32_t packColorRgb(const Color& c) {
    const auto clamp8 = [](float v) -> std::uint32_t {
      const float s = std::clamp(v, 0.0F, 1.0F);
      return static_cast<std::uint32_t>(s * 255.0F + 0.5F);
    };
    return (clamp8(c.r) << 24) | (clamp8(c.g) << 16) | (clamp8(c.b) << 8) | 0xFFU;
  }

  bool containsColorGlyph(PangoLayout* layout) {
    for (GSList* line = pango_layout_get_lines_readonly(layout); line != nullptr; line = line->next) {
      for (GSList* run = static_cast<PangoLayoutLine*>(line->data)->runs; run != nullptr; run = run->next) {
        const auto* glyphs = static_cast<PangoGlyphItem*>(run->data)->glyphs;
        for (int i = 0; i < glyphs->num_glyphs; ++i) {
          if (glyphs->glyphs[i].attr.is_color) {
            return true;
          }
        }
      }
    }
    return false;
  }

  bool containsColorAttribute(PangoLayout* layout) {
    PangoAttrList* attrs = pango_layout_get_attributes(layout);
    if (attrs == nullptr) {
      return false;
    }
    PangoAttrIterator* iterator = pango_attr_list_get_iterator(attrs);
    bool found = false;
    do {
      for (const auto type :
           {PANGO_ATTR_FOREGROUND, PANGO_ATTR_BACKGROUND, PANGO_ATTR_UNDERLINE_COLOR, PANGO_ATTR_STRIKETHROUGH_COLOR,
            PANGO_ATTR_OVERLINE_COLOR}) {
        found = found || pango_attr_iterator_get(iterator, type) != nullptr;
      }
    } while (!found && pango_attr_iterator_next(iterator));
    pango_attr_iterator_destroy(iterator);
    return found;
  }

  int pangoIndex(std::size_t offset, std::size_t size) {
    return static_cast<int>(std::min<std::size_t>({offset, size, std::numeric_limits<int>::max()}));
  }

  PangoRectangle cursorRect(PangoLayout* layout, std::size_t offset, std::size_t size) {
    PangoRectangle strong{};
    pango_layout_get_cursor_pos(layout, pangoIndex(offset, size), &strong, nullptr);
    return strong;
  }

  struct VerticalExtents {
    float top = 0.0F;
    float bottom = 0.0F;
    bool valid = false;
  };

  VerticalExtents clippingExtentsFromFont(PangoFont* font, float unitToLogicalPx) {
    if (font == nullptr) {
      return {};
    }

    hb_font_t* hbFont = pango_font_get_hb_font(font);
    if (hbFont == nullptr) {
      return {};
    }

    hb_position_t ascent = 0;
    hb_position_t descent = 0;
    hb_ot_metrics_get_position_with_fallback(hbFont, HB_OT_METRICS_TAG_HORIZONTAL_CLIPPING_ASCENT, &ascent);
    hb_ot_metrics_get_position_with_fallback(hbFont, HB_OT_METRICS_TAG_HORIZONTAL_CLIPPING_DESCENT, &descent);

    const float top = -static_cast<float>(ascent) * unitToLogicalPx;
    const float bottom = std::abs(static_cast<float>(descent) * unitToLogicalPx);
    if (!std::isfinite(top) || !std::isfinite(bottom) || bottom - top <= 0.0F) {
      return {};
    }

    return VerticalExtents{.top = top, .bottom = bottom, .valid = true};
  }

  VerticalExtents clippingExtentsFromSingleLineRuns(PangoLayout* layout, float unitToLogicalPx) {
    if (layout == nullptr || pango_layout_get_line_count(layout) != 1) {
      return {};
    }

    VerticalExtents out;
    PangoLayoutIter* iter = pango_layout_get_iter(layout);
    if (iter == nullptr) {
      return {};
    }

    do {
      PangoLayoutRun* run = pango_layout_iter_get_run_readonly(iter);
      if (run == nullptr || run->item == nullptr || run->item->analysis.font == nullptr) {
        continue;
      }

      const VerticalExtents runExtents = clippingExtentsFromFont(run->item->analysis.font, unitToLogicalPx);
      if (!runExtents.valid) {
        continue;
      }

      if (!out.valid) {
        out = runExtents;
      } else {
        out.top = std::min(out.top, runExtents.top);
        out.bottom = std::max(out.bottom, runExtents.bottom);
      }
    } while (pango_layout_iter_next_run(iter));

    pango_layout_iter_free(iter);
    return out;
  }

  class PangoSelectionLayout final : public TextSelectionLayout {
  public:
    PangoSelectionLayout(PangoLayout* layout, float scale) : m_layout(layout), m_unit(scale * PANGO_SCALE) {
      PangoRectangle logical{};
      pango_layout_get_extents(layout, nullptr, &logical);
      m_left = logical.x / PANGO_SCALE * PANGO_SCALE;
      m_baseline = pango_layout_get_baseline(layout);
    }

    ~PangoSelectionLayout() override { g_object_unref(m_layout); }

    std::string_view text() const override { return pango_layout_get_text(m_layout); }

    std::size_t indexAt(Vec2 point) const override {
      int index = 0, trailing = 0;
      pango_layout_xy_to_index(
          m_layout, m_left + static_cast<int>(point.x * m_unit), m_baseline + static_cast<int>(point.y * m_unit),
          &index, &trailing
      );
      const char* start = pango_layout_get_text(m_layout);
      return static_cast<std::size_t>(g_utf8_offset_to_pointer(start + index, trailing) - start);
    }

    std::vector<TextSelectionRect> rects(std::size_t begin, std::size_t end) const override {
      std::vector<TextSelectionRect> result;
      if (begin >= end || end > text().size()) {
        return result;
      }
      auto* iterator = pango_layout_get_iter(m_layout);
      do {
        auto* line = pango_layout_iter_get_line_readonly(iterator);
        if (begin >= static_cast<std::size_t>(line->start_index + line->length)
            || end <= static_cast<std::size_t>(line->start_index)) {
          continue;
        }
        int* ranges = nullptr;
        int count = 0, top = 0, bottom = 0;
        pango_layout_line_get_x_ranges(line, static_cast<int>(begin), static_cast<int>(end), &ranges, &count);
        pango_layout_iter_get_line_yrange(iterator, &top, &bottom);
        for (int i = 0; i < count; ++i) {
          const int left = ranges[i * 2];
          const int right = ranges[i * 2 + 1];
          if (right > left) {
            result.push_back(
                {static_cast<float>(left - m_left) / m_unit, static_cast<float>(top - m_baseline) / m_unit,
                 static_cast<float>(right - left) / m_unit, static_cast<float>(bottom - top) / m_unit}
            );
          }
        }
        g_free(ranges);
      } while (pango_layout_iter_next_line(iterator));
      pango_layout_iter_free(iterator);
      return result;
    }

  private:
    PangoLayout* m_layout;
    float m_unit;
    int m_left = 0;
    int m_baseline = 0;
  };

} // namespace

// ── Cache keys ──────────────────────────────────────────────────────────────

CairoTextRenderer::MetricsKey CairoTextRenderer::metricsKey(
    TextRasterScale scale, std::string_view text, const TextFont& font, float maxWidth, int maxLines, TextAlign align,
    TextEllipsize ellipsize, bool useMarkup
) {
  return {
      .text = std::string(text),
      .font = keyFont(font, scale.text),
      .maxWidthBits = floatKey(maxWidth),
      .scaleBits = floatKey(scale.content),
      .maxLines = static_cast<std::uint16_t>(std::max(0, maxLines)),
      .align = align,
      .ellipsize = ellipsize,
      .useMarkup = useMarkup,
  };
}

std::size_t CairoTextRenderer::MetricsKeyHash::operator()(const MetricsKey& k) const noexcept {
  std::uint64_t seed = kTextHashSalt;
  hashCombine(seed, std::hash<std::string>{}(k.text));
  hashCombine(seed, hashFont(k.font));
  hashCombine(seed, std::hash<std::uint32_t>{}(k.maxWidthBits));
  hashCombine(seed, std::hash<std::uint32_t>{}(k.scaleBits));
  hashCombine(seed, std::hash<std::uint16_t>{}(k.maxLines));
  hashCombine(seed, std::hash<std::uint8_t>{}(static_cast<std::uint8_t>(k.align)));
  hashCombine(seed, std::hash<std::uint8_t>{}(static_cast<std::uint8_t>(k.ellipsize)));
  hashCombine(seed, std::hash<bool>{}(k.useMarkup));
  return static_cast<std::size_t>(seed);
}

std::size_t CairoTextRenderer::CacheKeyHash::operator()(const CacheKey& k) const noexcept {
  std::uint64_t seed = MetricsKeyHash{}(k);
  hashCombine(seed, std::hash<std::uint32_t>{}(k.colorRgba));
  hashCombine(seed, std::hash<float>{}(k.codeRadiusScale));
  return static_cast<std::size_t>(seed);
}

std::size_t CairoTextRenderer::FontMetricsKeyHash::operator()(const FontMetricsKey& k) const noexcept {
  std::uint64_t seed = hashFont(k.font);
  hashCombine(seed, std::hash<std::uint32_t>{}(k.scaleBits));
  return static_cast<std::size_t>(seed);
}

// ── Lifecycle ───────────────────────────────────────────────────────────────

CairoTextRenderer::CairoTextRenderer() = default;

CairoTextRenderer::~CairoTextRenderer() { cleanup(); }

void CairoTextRenderer::initialize(RenderBackend* backend, TextureManager* textures) {
  m_backend = backend;
  m_textureManager = textures;

  if (FcInit()) {
    m_fontConfigInitialized = true;
  } else {
    kLog.warn("fontconfig initialization failed");
  }

  if (cairo_version() < CAIRO_VERSION_ENCODE(1, 18, 0)) {
    kLog.warn("cairo version {} (<1.18): COLR v1 color emoji will not render", cairo_version_string());
  }

  m_fontMap = pango_cairo_font_map_new();
  m_pangoContext = pango_font_map_create_context(m_fontMap);
  pango_context_set_base_dir(m_pangoContext, m_baseDirRtl ? PANGO_DIRECTION_RTL : PANGO_DIRECTION_LTR);

  // Force grayscale AA only. The tinted fast path rasterizes to A8 coverage and
  // tints in the shader (u_tint), which cannot carry per-channel subpixel/LCD
  // coverage, so subpixel AA can't be honored regardless of Fontconfig.
  // hint_style and hint_metrics are left at DEFAULT so the user's Fontconfig
  // hinting settings apply. measure() and draw() stay consistent because both
  // load fonts from this same shared PangoContext, not because of any specific
  // option value.
  cairo_font_options_t* fontOptions = cairo_font_options_create();
  cairo_font_options_set_antialias(fontOptions, CAIRO_ANTIALIAS_GRAY);
  pango_cairo_context_set_font_options(m_pangoContext, fontOptions);
  cairo_font_options_destroy(fontOptions);

  // Reserve bucket count up front so CacheMap iterators remain stable for the
  // lifetime of every entry; we rely on that stability to keep LRU list
  // entries (which hold map iterators) valid.
  m_cache.max_load_factor(1.0F);
  m_cache.reserve(kMaxCacheEntries + 16);

  m_metricsCache.max_load_factor(1.0F);
  m_metricsCache.reserve(kMaxMetricsEntries + 16);

  m_fontMetricsCache.max_load_factor(1.0F);
  m_fontMetricsCache.reserve(kMaxFontMetricsEntries + 16);
}

void CairoTextRenderer::cleanup() {
  clearCaches();

  if (m_pangoContext != nullptr) {
    g_object_unref(m_pangoContext);
    m_pangoContext = nullptr;
  }
  if (m_fontMap != nullptr) {
    g_object_unref(m_fontMap);
    m_fontMap = nullptr;
  }
  if (m_fontConfigInitialized) {
    FcFini();
    m_fontConfigInitialized = false;
  }
  m_backend = nullptr;
  m_textureManager = nullptr;
}

void CairoTextRenderer::clearCaches() {
  invalidateGlyphTextures();
  m_metricsCache.clear();
  m_fontMetricsCache.clear();
}

void CairoTextRenderer::invalidateGlyphTextures() {
  for (auto& [key, entry] : m_cache) {
    for (auto& tile : entry.tiles) {
      if (m_textureManager != nullptr) {
        m_textureManager->unload(tile.texture);
      }
    }
  }
  m_cache.clear();
  m_lru.clear();
  m_cacheBytes = 0;
}

void CairoTextRenderer::abandonGlyphTextures() noexcept {
  m_cache.clear();
  m_lru.clear();
  m_cacheBytes = 0;
}

void CairoTextRenderer::setFontFamilies(text::FontFamilies families) {
  if (m_fontFamilies == families) {
    return;
  }
  m_fontFamilies = std::move(families);
  text::invalidateFontWeightCatalogCache();
  clearCaches();
}

void CairoTextRenderer::setBaseDirection(bool rtl) {
  if (m_baseDirRtl == rtl) {
    return;
  }
  m_baseDirRtl = rtl;
  if (m_pangoContext != nullptr) {
    pango_context_set_base_dir(m_pangoContext, rtl ? PANGO_DIRECTION_RTL : PANGO_DIRECTION_LTR);
  }
  clearCaches();
}

void CairoTextRenderer::notifyFontConfigChanged() {
  text::invalidateFontWeightCatalogCache();
  if (m_fontMap != nullptr && PANGO_IS_FC_FONT_MAP(m_fontMap)) {
    // PangoFcFontMap caches its fontconfig view; this forces it to re-read the
    // current FcConfig (which is where FcConfigAppFontAddFile added the font).
    pango_fc_font_map_config_changed(PANGO_FC_FONT_MAP(m_fontMap));
  }
  clearCaches();
}

void CairoTextRenderer::maybeSyncFontConfig() {
  const std::uint64_t generation = text::fontConfigGeneration();
  if (generation == m_syncedFontGeneration) {
    return;
  }
  m_syncedFontGeneration = generation;
  notifyFontConfigChanged();
}

// ── Layout construction ─────────────────────────────────────────────────────

PangoFontDescription* CairoTextRenderer::newFontDescription(TextRasterScale scale, const TextFont& font) const {
  PangoFontDescription* desc = pango_font_description_new();
  const auto& family = font.family.empty() ? m_fontFamilies.regular
      : font.family == "monospace"         ? m_fontFamilies.monospace
                                           : font.family;
  pango_font_description_set_family(desc, family.c_str());
  pango_font_description_set_weight(desc, static_cast<PangoWeight>(font.weight));
  pango_font_description_set_style(desc, font.italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
  pango_font_description_set_absolute_size(desc, static_cast<double>(rasterFontSize(scale, font)) * PANGO_SCALE);
  return desc;
}

PangoLayout* CairoTextRenderer::buildLayout(
    TextRasterScale scale, std::string_view text, const TextFont& font, float maxWidth, int maxLines, TextAlign align,
    TextEllipsize ellipsize, bool useMarkup
) const {
  const float maxWidthPxScaled = maxWidth * scale.content;
  const PangoEllipsizeMode pangoEllipsize = ellipsize == TextEllipsize::Start ? PANGO_ELLIPSIZE_START
      : ellipsize == TextEllipsize::Middle                                    ? PANGO_ELLIPSIZE_MIDDLE
                                                                              : PANGO_ELLIPSIZE_END;
  PangoLayout* layout = pango_layout_new(m_pangoContext);

  PangoFontDescription* desc = newFontDescription(scale, font);
  pango_layout_set_font_description(layout, desc);
  pango_font_description_free(desc);

  if (useMarkup) {
    pango_layout_set_markup(layout, text.data(), static_cast<int>(text.size()));
    text::padInlineCode(layout, rasterFontSize(scale, font), m_fontFamilies.monospace.c_str());
  } else {
    pango_layout_set_text(layout, text.data(), static_cast<int>(text.size()));
  }

  // Honor embedded newlines as real line breaks (notifications etc. pre-wrap
  // into '\n'-separated lines). Leaving single_paragraph_mode off lets Pango
  // treat each '\n' as its own paragraph instead of collapsing to one line.
  //
  // maxLines is the line budget: >0 caps the layout to that many lines and
  // ellipsizes the overflow; 0 means "as many lines as the content needs" (a
  // label box-centered in a constrained container wraps freely). The ellipsis
  // only appears when the content exceeds an explicit budget.
  //
  // kHardMaxLines is a safety backstop so a pathological caller (or a runaway
  // log-style payload) can't ask Pango to shape tens of thousands of lines and
  // blow up memory / GL textures. Higher than any real UI needs, so unlimited
  // wrap never reaches it in practice.
  constexpr int kHardMaxLines = 500;
  if (!font.features.empty() || maxWidthPxScaled > 0.0F) {
    PangoAttrList* existingAttrs = pango_layout_get_attributes(layout);
    PangoAttrList* attrs = existingAttrs != nullptr ? pango_attr_list_copy(existingAttrs) : pango_attr_list_new();
    if (!font.features.empty()) {
      PangoAttribute* featureAttr = pango_attr_font_features_new(font.features.c_str());
      featureAttr->start_index = 0;
      featureAttr->end_index = PANGO_ATTR_INDEX_TO_TEXT_END;
      pango_attr_list_insert(attrs, featureAttr);
    }
    if (maxWidthPxScaled > 0.0F) {
      // Avoid Pango inserting hyphens at intra-word line breaks (looks like stray "-" in wrapped UI text).
      PangoAttribute* hyphens = pango_attr_insert_hyphens_new(FALSE);
      hyphens->start_index = 0;
      hyphens->end_index = PANGO_ATTR_INDEX_TO_TEXT_END;
      pango_attr_list_insert(attrs, hyphens);
    }
    pango_layout_set_attributes(layout, attrs);
    pango_attr_list_unref(attrs);
  }

  if (maxWidthPxScaled > 0.0F) {
    const int lineBudget = maxLines > 0 ? std::min(maxLines, kHardMaxLines) : kHardMaxLines;
    pango_layout_set_width(layout, static_cast<int>(maxWidthPxScaled * PANGO_SCALE));
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_height(layout, -lineBudget);
    pango_layout_set_ellipsize(layout, pangoEllipsize);
  } else {
    pango_layout_set_width(layout, -1);
    if (maxLines > 0) {
      const int lineBudget = std::min(maxLines, kHardMaxLines);
      pango_layout_set_height(layout, -lineBudget);
      pango_layout_set_ellipsize(layout, pangoEllipsize);
    }
  }

  PangoAlignment pangoAlign = PANGO_ALIGN_LEFT;
  if (align == TextAlign::Center) {
    pangoAlign = PANGO_ALIGN_CENTER;
  } else if (align == TextAlign::End) {
    pangoAlign = PANGO_ALIGN_RIGHT;
  }
  pango_layout_set_alignment(layout, pangoAlign);
  if (ellipsize == TextEllipsize::Middle && maxLines == 1 && !useMarkup && maxWidthPxScaled > 0.0F) {
    compactMiddleEllipsis(layout);
  }

  return layout;
}

TextMetrics CairoTextRenderer::metricsFromLayout(float contentScale, PangoLayout* layout) const {
  PangoRectangle ink;
  PangoRectangle logical;
  pango_layout_get_extents(layout, &ink, &logical);
  const int baselinePango = pango_layout_get_baseline(layout);

  const float invScale = 1.0F / contentScale;
  const float pscale = 1.0F / static_cast<float>(PANGO_SCALE);

  const float width = static_cast<float>(logical.width) * pscale * invScale;

  // Pango logical rect y is 0 at top of layout box; baseline is offset from top.
  const float ascent = static_cast<float>(baselinePango - logical.y) * pscale * invScale;
  const float descent = static_cast<float>(logical.height - (baselinePango - logical.y)) * pscale * invScale;
  const float inkTop = static_cast<float>(ink.y - baselinePango) * pscale * invScale;
  const float inkBottom = static_cast<float>(ink.y + ink.height - baselinePango) * pscale * invScale;
  const float inkLeft = static_cast<float>(ink.x) * pscale * invScale;
  const float inkRight = static_cast<float>(ink.x + ink.width) * pscale * invScale;
  const auto stableExtents = clippingExtentsFromSingleLineRuns(layout, pscale * invScale);

  TextMetrics m;
  m.width = width;
  m.left = 0.0F;
  m.right = width;
  m.top = stableExtents.valid ? std::min(stableExtents.top, -ascent) : -ascent;
  m.bottom = stableExtents.valid ? std::max(stableExtents.bottom, descent) : descent;
  m.inkTop = inkTop;
  m.inkBottom = inkBottom;
  m.inkLeft = inkLeft;
  m.inkRight = inkRight;
  m.lineCount = pango_layout_get_line_count(layout);
  // Whole raster pixels, as rasterizeLayout's blockLeftPx.
  m.alignOffsetX = static_cast<float>(logical.x / PANGO_SCALE) * invScale;
  return m;
}

// ── measure / truncate ──────────────────────────────────────────────────────

TextMetrics CairoTextRenderer::measure(
    TextRasterScale scale, std::string_view text, const TextFont& font, float maxWidth, int maxLines, TextAlign align,
    TextEllipsize ellipsize, bool useMarkup
) {
  maybeSyncFontConfig();
  if (m_pangoContext == nullptr || text.empty()) {
    return {};
  }

  MetricsKey key = metricsKey(scale, text, font, maxWidth, maxLines, align, ellipsize, useMarkup);
  auto it = m_metricsCache.find(key);
  if (it != m_metricsCache.end()) {
    return it->second;
  }

  PangoLayout* layout = buildLayout(scale, text, font, maxWidth, maxLines, align, ellipsize, useMarkup);
  const auto metrics = metricsFromLayout(scale.content, layout);
  g_object_unref(layout);

  if (m_metricsCache.size() >= kMaxMetricsEntries) {
    m_metricsCache.clear();
  }
  m_metricsCache.emplace(std::move(key), metrics);
  return metrics;
}

TextMetrics CairoTextRenderer::measureFont(TextRasterScale scale, const TextFont& font) const {
  if (m_pangoContext == nullptr) {
    return {};
  }

  FontMetricsKey cacheKey{.font = keyFont(font, scale.text), .scaleBits = floatKey(scale.content)};
  if (auto it = m_fontMetricsCache.find(cacheKey); it != m_fontMetricsCache.end()) {
    return it->second;
  }

  PangoFontDescription* desc = newFontDescription(scale, font);

  PangoFontMetrics* metrics = pango_context_get_metrics(m_pangoContext, desc, pango_language_get_default());
  if (metrics == nullptr) {
    pango_font_description_free(desc);
    return {};
  }

  const float invScale = 1.0F / scale.content;
  const float pscale = 1.0F / static_cast<float>(PANGO_SCALE);
  const float ascent = static_cast<float>(pango_font_metrics_get_ascent(metrics)) * pscale * invScale;
  const float descent = static_cast<float>(pango_font_metrics_get_descent(metrics)) * pscale * invScale;
  pango_font_metrics_unref(metrics);

  TextMetrics out;
  out.top = -ascent;
  out.bottom = descent;

  PangoFont* pangoFont = pango_context_load_font(m_pangoContext, desc);
  if (pangoFont != nullptr) {
    const auto stableExtents = clippingExtentsFromFont(pangoFont, pscale * invScale);
    if (stableExtents.valid) {
      out.top = stableExtents.top;
      out.bottom = stableExtents.bottom;
    }
    g_object_unref(pangoFont);
  }

  // Cap height = measured ink of a flat-topped capital, not the font's declared
  // OS/2 value (which is unreliable across fonts).
  PangoLayout* capLayout = pango_layout_new(m_pangoContext);
  pango_layout_set_font_description(capLayout, desc);
  pango_layout_set_text(capLayout, "H", 1);
  PangoRectangle capInk;
  pango_layout_get_extents(capLayout, &capInk, nullptr);
  const int capBaseline = pango_layout_get_baseline(capLayout);
  const float capHeight = static_cast<float>(capBaseline - capInk.y) * pscale * invScale;
  out.capHeight = std::isfinite(capHeight) && capHeight > 0.0F ? capHeight : 0.0F;
  g_object_unref(capLayout);

  pango_font_description_free(desc);

  if (m_fontMetricsCache.size() >= kMaxFontMetricsEntries) {
    m_fontMetricsCache.clear();
  }
  m_fontMetricsCache.emplace(std::move(cacheKey), out);
  return out;
}

void CairoTextRenderer::measureCursorStops(
    TextRasterScale scale, std::string_view text, const TextFont& font, const std::vector<std::size_t>& byteOffsets,
    std::vector<float>& outStops
) {
  maybeSyncFontConfig();
  outStops.clear();
  if (byteOffsets.empty() || m_pangoContext == nullptr || text.empty()) {
    outStops.resize(byteOffsets.size(), 0.0F);
    return;
  }

  outStops.reserve(byteOffsets.size());
  g_autoptr(PangoLayout) layout = buildLayout(scale, text, font, 0.0F, 0, TextAlign::Start);
  const float unit = 1.0F / (PANGO_SCALE * scale.content);
  if (text::trySingleLineCursorStops(layout, byteOffsets, unit, outStops)) {
    return;
  }
  outStops.clear();
  for (const std::size_t offset : byteOffsets) {
    outStops.push_back(static_cast<float>(cursorRect(layout, offset, text.size()).x) * unit);
  }
}

void CairoTextRenderer::measureCursorStopsWrapped(
    TextRasterScale scale, std::string_view text, const TextFont& font, const std::vector<std::size_t>& byteOffsets,
    float maxWidth, std::vector<TextCursorStop>& outStops
) {
  maybeSyncFontConfig();
  outStops.clear();
  const float fontSize = font.size * scale.text;
  const float fallbackHeight = fontSize > 0.0F ? fontSize : 1.0F;
  if (byteOffsets.empty() || m_pangoContext == nullptr || text.empty()) {
    outStops.resize(byteOffsets.size(), TextCursorStop{0.0F, 0.0F, fallbackHeight});
    return;
  }

  // Match the wrapping maxLines=0 layout used for drawing.
  outStops.reserve(byteOffsets.size());
  g_autoptr(PangoLayout) layout = buildLayout(scale, text, font, maxWidth, 0, TextAlign::Start);
  const float unit = 1.0F / (PANGO_SCALE * scale.content);
  for (const std::size_t offset : byteOffsets) {
    const auto strong = cursorRect(layout, offset, text.size());
    outStops.push_back(
        {static_cast<float>(strong.x) * unit, static_cast<float>(strong.y) * unit,
         static_cast<float>(strong.height) * unit}
    );
  }
}

std::unique_ptr<TextSelectionLayout> CairoTextRenderer::makeTextSelectionLayout(
    TextRasterScale scale, std::string_view text, const TextFont& font, float maxWidth, int maxLines, TextAlign align,
    TextEllipsize ellipsize, bool markup
) {
  maybeSyncFontConfig();
  if (m_pangoContext == nullptr || text.empty()) {
    return nullptr;
  }
  return std::make_unique<PangoSelectionLayout>(
      buildLayout(scale, text, font, maxWidth, maxLines, align, ellipsize, markup), scale.content
  );
}

void CairoTextRenderer::measureCharSpans(
    TextRasterScale scale, std::string_view text, const TextFont& font, const std::vector<std::size_t>& byteOffsets,
    std::vector<TextCharSpan>& outSpans
) {
  maybeSyncFontConfig();
  outSpans.clear();
  if (m_pangoContext == nullptr || text.empty() || byteOffsets.size() < 2) {
    return;
  }
  outSpans.reserve(byteOffsets.size() - 1);
  // Same layout as measureCursorStops, so spans and caret stops share one coordinate space.
  g_autoptr(PangoLayout) layout = buildLayout(scale, text, font, 0.0F, 0, TextAlign::Start);
  const float unit = 1.0F / (PANGO_SCALE * scale.content);
  for (std::size_t i = 0; i + 1 < byteOffsets.size(); ++i) {
    PangoRectangle pos{};
    // Width is negative for a right-to-left character.
    pango_layout_index_to_pos(layout, pangoIndex(byteOffsets[i], text.size()), &pos);
    const float x0 = static_cast<float>(pos.x) * unit;
    const float x1 = static_cast<float>(pos.x + pos.width) * unit;
    outSpans.push_back(TextCharSpan{std::min(x0, x1), std::max(x0, x1)});
  }
}

// ── Cache management ────────────────────────────────────────────────────────

void CairoTextRenderer::touch(CacheMap::iterator it) {
  // Splice the LRU node to the front (most-recently-used).
  m_lru.splice(m_lru.begin(), m_lru, it->second.lruIt);
}

void CairoTextRenderer::evict(CacheMap::iterator it) {
  for (auto& tile : it->second.tiles) {
    if (m_textureManager != nullptr) {
      m_textureManager->unload(tile.texture);
    }
  }
  m_cacheBytes -= it->second.bytes;
  m_lru.erase(it->second.lruIt);
  m_cache.erase(it);
}

void CairoTextRenderer::evictIfNeeded() {
  // Never evict the most-recently-used entry (LRU front). This protects the
  // just-inserted entry from self-eviction in the case where a single text
  // block (e.g. a multi-megabyte code preview) is larger than kMaxCacheBytes
  // on its own; we'd otherwise walk the LRU from back to front, evict every
  // older entry, then evict our own new entry and return a dangling pointer.
  while (m_lru.size() > 1 && (m_cache.size() > kMaxCacheEntries || m_cacheBytes > kMaxCacheBytes)) {
    const CacheKey* keyPtr = m_lru.back();
    auto mapIt = m_cache.find(*keyPtr);
    if (mapIt == m_cache.end()) {
      m_lru.pop_back();
      continue;
    }
    evict(mapIt);
  }
}

CairoTextRenderer::CacheEntry* CairoTextRenderer::lookupOrRasterize(
    TextRasterScale scale, std::string_view text, const TextFont& font, float maxWidth, int maxLines, TextAlign align,
    const Color& color, TextEllipsize ellipsize, bool useMarkup
) {
  // Tinted (A8 coverage) entries are color-independent: the shader applies
  // u_tint at draw time, so one cache entry serves every color. RGBA entries
  // (color markup or COLR emoji) bake default ink color into the Cairo
  // surface, so rgb must be part of the key. Alpha is normalized to 1.0 in
  // the key AND in the rasterized source so opacity animations on mixed
  // strings still reuse one entry.
  CacheKey key{metricsKey(scale, text, font, maxWidth, maxLines, align, ellipsize, useMarkup)};
  if (useMarkup) {
    key.codeRadiusScale = Style::cornerRadiusScale();
  }
  auto it = m_cache.find(key);
  if (it != m_cache.end()) {
    touch(it);
    return &it->second;
  }

  key.colorRgba = packColorRgb(color);
  it = m_cache.find(key);
  if (it != m_cache.end()) {
    touch(it);
    return &it->second;
  }

  PangoLayout* layout = buildLayout(scale, text, font, maxWidth, maxLines, align, ellipsize, useMarkup);
  const bool tinted = !(useMarkup && containsColorAttribute(layout)) && !containsColorGlyph(layout);
  if (tinted) {
    key.colorRgba = 0U;
  }
  Color rasterColor = color;
  if (!tinted) {
    rasterColor.a = 1.0F;
  }
  CacheEntry entry{
      text::rasterizeText(
          layout, rasterColor, tinted, key.codeRadiusScale, m_backend->maxTextureSize(), *m_textureManager
      ),
      {}
  };
  const auto metrics = metricsFromLayout(scale.content, layout);
  g_object_unref(layout);

  if (m_metricsCache.size() >= kMaxMetricsEntries) {
    m_metricsCache.clear();
  }
  m_metricsCache.emplace(static_cast<const MetricsKey&>(key), metrics);

  auto [ins, inserted] = m_cache.emplace(std::move(key), std::move(entry));
  m_lru.push_front(&ins->first);
  ins->second.lruIt = m_lru.begin();
  m_cacheBytes += ins->second.bytes;

  evictIfNeeded();
  return &ins->second;
}

// ── draw ────────────────────────────────────────────────────────────────────

void CairoTextRenderer::draw(
    TextRasterScale scale, float surfaceWidth, float surfaceHeight, float x, float baselineY, std::string_view text,
    const TextFont& font, const Color& color, const Mat3& transform, float maxWidth, int maxLines, TextAlign align,
    TextEllipsize ellipsize, bool useMarkup, Vec2 bufferScale
) {
  maybeSyncFontConfig();
  if (m_pangoContext == nullptr || m_backend == nullptr || text.empty()) {
    return;
  }

  CacheEntry* entry = lookupOrRasterize(scale, text, font, maxWidth, maxLines, align, color, ellipsize, useMarkup);
  if (entry == nullptr || entry->tiles.empty()) {
    return;
  }

  const float invScale = 1.0F / scale.content;
  const float quadW = static_cast<float>(entry->pixelWidth) * invScale;
  const float baselineLocal = entry->baselinePx * invScale;

  // Translate the quad so that `baselineY` (local) lines up with the raster
  // surface's baseline row. With baselineY=0 (callers using Label), the surface
  // is shifted up by `baselineLocal`, placing the baseline at local y=0.
  // Shift left by inkOffsetX so the logical text origin stays at `x`.
  const float inkOffX = entry->inkOffsetX * invScale;
  const float pixelScaleX = bufferScale.x > 0.0F ? bufferScale.x : scale.content;
  const float pixelScaleY = bufferScale.y > 0.0F ? bufferScale.y : scale.content;
  Mat3 textTransform = transform * Mat3::translation(x, baselineY);
  const bool unitAxisAligned = isUnitAxisAligned(textTransform);
  if (unitAxisAligned) {
    // Keep raster texels aligned with buffer pixels after the buffer extent is rounded.
    textTransform.m[0] *= scale.content / pixelScaleX;
    textTransform.m[4] *= scale.content / pixelScaleY;
  }
  Mat3 baseWorld = textTransform * Mat3::translation(-inkOffX, -baselineLocal);
  if (unitAxisAligned) {
    baseWorld.m[6] = snapToBufferPixel(baseWorld.m[6], pixelScaleX);
    baseWorld.m[7] = snapToBufferPixel(baseWorld.m[7], pixelScaleY);
  }

  // Emit one quad per tile. Tiles share the same X/width and abut on exact
  // buffer-pixel boundaries (pixelYOffset is an integer number of raster
  // pixels), so there is no seam between adjacent tiles even at fractional
  // content scales.
  for (const auto& tile : entry->tiles) {
    const float tileYLocal = static_cast<float>(tile.pixelYOffset) * invScale;
    const float tileH = static_cast<float>(tile.pixelHeight) * invScale;
    const Mat3 tileWorld = baseWorld * Mat3::translation(0.0F, tileYLocal);
    if (entry->tinted) {
      m_backend->drawGlyph(
          RenderGlyphDraw{
              .texture = tile.texture.id,
              .surfaceWidth = surfaceWidth,
              .surfaceHeight = surfaceHeight,
              .width = quadW,
              .height = tileH,
              .opacity = 1.0F,
              .tint = color,
              .tinted = true,
              .transform = tileWorld,
          }
      );
    } else {
      // RGBA entries are rasterized at alpha=1.0 and color-keyed by rgb, so
      // the caller's alpha is applied here as opacity.
      m_backend->drawGlyph(
          RenderGlyphDraw{
              .texture = tile.texture.id,
              .surfaceWidth = surfaceWidth,
              .surfaceHeight = surfaceHeight,
              .width = quadW,
              .height = tileH,
              .opacity = color.a,
              .transform = tileWorld,
          }
      );
    }
  }
}
