#include "render/text/pango_cursor_stops.h"

#include <cstdint>
#include <utility>

namespace text {

  // Walk plain LTR text once. Asking Pango to scan the entire line at every
  // offset makes a long paste quadratic (cursorStopsCase).
  bool trySingleLineCursorStops(
      PangoLayout* layout, const std::vector<std::size_t>& offsets, float unit, std::vector<float>& stops
  ) {
    int count = 0;
    const auto* attrs = pango_layout_get_log_attrs_readonly(layout, &count);
    if (offsets.empty() || !std::cmp_equal(count, offsets.size()) || pango_layout_get_line_count(layout) != 1) {
      return false;
    }

    const auto* line = pango_layout_get_line_readonly(layout, 0);
    if (!std::cmp_equal(line->length, offsets.back())) {
      return false;
    }

    const char* text = pango_layout_get_text(layout);
    std::vector<int> logClusters;
    std::int64_t x = 0;
    for (auto* node = line->runs; node != nullptr; node = node->next) {
      auto* run = static_cast<PangoGlyphItem*>(node->data);
      if (run->item->analysis.level != 0) {
        return false;
      }
      PangoGlyphItemIter cluster{};
      for (auto valid = pango_glyph_item_iter_init_start(&cluster, run, text); valid;
           valid = pango_glyph_item_iter_next_cluster(&cluster)) {
        PangoGlyphString glyphs{
            .num_glyphs = cluster.end_glyph - cluster.start_glyph,
            .glyphs = run->glyphs->glyphs + cluster.start_glyph,
        };
        // A font can give ligatures uneven caret positions. Give Pango
        // just this cluster, with its byte offsets rebased to zero.
        if (cluster.end_char - cluster.start_char > 1) {
          logClusters.assign(static_cast<std::size_t>(glyphs.num_glyphs), 0);
          glyphs.log_clusters = logClusters.data();
        }
        const char* start = text + cluster.start_index;
        const int length = cluster.end_index - cluster.start_index;
        for (const char* p = start; p < start + length; p = g_utf8_next_char(p)) {
          const auto i = stops.size();
          if (i >= offsets.size() || !attrs[i].is_cursor_position || !std::cmp_equal(p - text, offsets[i])) {
            return false;
          }
          int dx = 0;
          if (p != start) {
            pango_glyph_string_index_to_x(
                &glyphs, start, length, &run->item->analysis, static_cast<int>(p - start), FALSE, &dx
            );
          }
          stops.push_back(static_cast<float>(x + dx) * unit);
        }
        x += pango_glyph_string_get_width(&glyphs);
      }
    }
    stops.push_back(static_cast<float>(x) * unit);
    return stops.size() == offsets.size();
  }

} // namespace text
