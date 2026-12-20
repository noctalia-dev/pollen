#include "screenshot/annotate/text_layout.h"

#include <algorithm>
#include <map>
#include <string>
#include <tuple>

namespace screenshot::annotate {
  namespace {

    constexpr const char* kTextFontFamily = "Sans Bold";

    [[nodiscard]] PangoFontDescription* makeTextFont(double sizePx) {
      PangoFontDescription* font = pango_font_description_from_string(kTextFontFamily);
      pango_font_description_set_absolute_size(font, std::max(1.0, sizePx) * PANGO_SCALE);
      return font;
    }

    TextMetrics measureTextUncached(const Annotation& annotation, std::size_t cursor) {
      cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_A8, 1, 1);
      cairo_t* cr = cairo_create(surface);
      PangoLayout* layout = pango_cairo_create_layout(cr);
      applyTextLayout(layout, annotation);

      int layoutWidth = 0;
      int layoutHeight = 0;
      pango_layout_get_pixel_size(layout, &layoutWidth, &layoutHeight);
      const double baseline = static_cast<double>(pango_layout_get_baseline(layout)) / PANGO_SCALE;
      PangoLayoutLine* line = pango_layout_get_line_readonly(layout, 0);
      const bool rtl = line != nullptr && pango_layout_line_get_resolved_direction(line) == PANGO_DIRECTION_RTL;
      PangoRectangle strong{};
      pango_layout_get_cursor_pos(layout, static_cast<int>(cursor), &strong, nullptr);

      g_object_unref(layout);
      cairo_destroy(cr);
      cairo_surface_destroy(surface);

      // The anchor is the paragraph's start edge, so right-to-left text extends left of it.
      const auto width = static_cast<double>(layoutWidth);
      const double left = rtl ? -width : 0.0;
      return TextMetrics{
          .left = left,
          .top = -baseline,
          .width = width,
          .height = static_cast<double>(layoutHeight),
          .caretX = left + (static_cast<double>(strong.x) / PANGO_SCALE),
          .rtl = rtl,
      };
    }
  } // namespace

  void applyTextLayout(PangoLayout* layout, const Annotation& annotation) {
    PangoFontDescription* font = makeTextFont(annotation.width);
    pango_layout_set_font_description(layout, font);
    pango_font_description_free(font);
    pango_layout_set_single_paragraph_mode(layout, TRUE);
    pango_layout_set_text(layout, annotation.text.c_str(), -1);
  }

  TextMetrics textMetrics(const Annotation& annotation, std::optional<std::size_t> cursor) {
    // Pango measurement dominates hit testing and dirty-rect math during a text edit,
    // so results are memoized per content, font size, and caret position.
    std::size_t offset = std::min(cursor.value_or(annotation.text.size()), annotation.text.size());
    while (offset > 0
           && offset < annotation.text.size()
           && (static_cast<unsigned char>(annotation.text[offset]) & 0xC0U) == 0x80U) {
      --offset;
    }
    static std::map<std::tuple<std::string, double, std::size_t>, TextMetrics> cache;
    const auto key = std::tuple{annotation.text, annotation.width, offset};
    const auto it = cache.find(key);
    if (it != cache.end()) {
      return it->second;
    }
    if (cache.size() > 512) {
      cache.clear();
    }
    const TextMetrics metrics = measureTextUncached(annotation, offset);
    cache.emplace(key, metrics);
    return metrics;
  }
  AnnotationRect measureText(const Annotation& annotation) {
    if (annotation.points.empty()) {
      return AnnotationRect{};
    }
    const TextMetrics metrics = textMetrics(annotation);
    return AnnotationRect{
        .x = annotation.points.front().x + metrics.left,
        .y = annotation.points.front().y + metrics.top,
        .width = metrics.width,
        .height = metrics.height,
    };
  }

  AnnotationRect measureTextCaret(const Annotation& annotation, double caretWidth, std::optional<std::size_t> cursor) {
    if (annotation.points.empty()) {
      return AnnotationRect{};
    }
    const TextMetrics metrics = textMetrics(annotation, cursor);
    const AnnotationPoint anchor = annotation.points.front();
    return AnnotationRect{
        .x = anchor.x + metrics.caretX - (metrics.rtl ? caretWidth : 0.0),
        .y = anchor.y + metrics.top,
        .width = caretWidth,
        .height = metrics.height,
    };
  }
} // namespace screenshot::annotate
