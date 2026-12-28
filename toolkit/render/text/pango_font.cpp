#include "render/text/pango_font.h"

#include "render/text/font_registry.h"

#include <cstdint>
#include <memory>
#include <pango/pangocairo.h>
#include <pango/pangofc-fontmap.h>

namespace text {

  PangoFontMap* fontMap() {
    // A font map is not thread-safe. Pango's own per-thread default is never freed, which leak checkers report.
    thread_local const std::unique_ptr<PangoFontMap, decltype(&g_object_unref)> map(
        pango_cairo_font_map_new(), g_object_unref
    );
    thread_local std::uint64_t syncedGeneration = 0;
    if (const auto generation = fontConfigGeneration(); generation != syncedGeneration) {
      syncedGeneration = generation;
      if (PANGO_IS_FC_FONT_MAP(map.get())) {
        pango_fc_font_map_set_config(PANGO_FC_FONT_MAP(map.get()), fontConfig().get());
      }
    }
    return map.get();
  }

  PangoContext* newFontContext() {
    PangoContext* context = pango_font_map_create_context(fontMap());
    // Force grayscale AA only. The renderer's tinted fast path rasterizes to A8 coverage and tints in the
    // shader, which cannot carry per-channel subpixel coverage, and exported images have no known subpixel
    // order. hint_style and hint_metrics are left at DEFAULT so the user's Fontconfig hinting settings apply.
    cairo_font_options_t* options = cairo_font_options_create();
    cairo_font_options_set_antialias(options, CAIRO_ANTIALIAS_GRAY);
    pango_cairo_context_set_font_options(context, options);
    cairo_font_options_destroy(options);
    return context;
  }

  PangoFontDescription* newFontDescription(const TextFont& font, const FontFamilies& families, double pixels) {
    const auto& family = font.family.empty()                        ? families.regular
        : g_ascii_strcasecmp(font.family.c_str(), "monospace") == 0 ? families.monospace
                                                                    : font.family;
    PangoFontDescription* desc = pango_font_description_new();
    pango_font_description_set_family(desc, family.c_str());
    pango_font_description_set_weight(desc, static_cast<PangoWeight>(font.weight));
    pango_font_description_set_style(desc, font.italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
    pango_font_description_set_absolute_size(desc, pixels * PANGO_SCALE);
    return desc;
  }

} // namespace text
