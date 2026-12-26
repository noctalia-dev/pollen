#include "render/text/inline_code.h"

#include "render/core/color.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <pango/pangocairo.h>
#include <ranges>
#include <string>
#include <string_view>

namespace {

  constexpr std::string_view kCodeEdge = "\u2060";
  constexpr float kCodePadEm = 0.3F;
  constexpr float kCodeRadiusEm = 0.25F;
  constexpr double kCodeTint = 0.16;

  bool isCodeFamily(const PangoAttribute* attr) {
    return attr->klass->type == PANGO_ATTR_FAMILY
        && g_ascii_strcasecmp(reinterpret_cast<const PangoAttrString*>(attr)->value, "monospace") == 0;
  }

  void roundedRect(cairo_t* cr, double x, double y, double width, double height, double radius) {
    constexpr double kQuarter = G_PI / 2;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + width - radius, y + radius, radius, -kQuarter, 0);
    cairo_arc(cr, x + width - radius, y + height - radius, radius, 0, kQuarter);
    cairo_arc(cr, x + radius, y + height - radius, radius, kQuarter, 2 * kQuarter);
    cairo_arc(cr, x + radius, y + radius, radius, 2 * kQuarter, 3 * kQuarter);
    cairo_close_path(cr);
  }

} // namespace

namespace text {

  void padInlineCode(PangoLayout* layout, float fontSizePx, const char* monospace) {
    PangoAttrList* parsed = pango_layout_get_attributes(layout);
    if (parsed == nullptr) {
      return;
    }
    std::vector<std::pair<int, int>> runs;
    GSList* list = pango_attr_list_get_attributes(parsed);
    for (GSList* it = list; it != nullptr; it = it->next) {
      const auto* attr = static_cast<PangoAttribute*>(it->data);
      if (isCodeFamily(attr) && attr->end_index > attr->start_index) {
        runs.emplace_back(static_cast<int>(attr->start_index), static_cast<int>(attr->end_index));
      }
    }
    g_slist_free_full(list, reinterpret_cast<GDestroyNotify>(pango_attribute_destroy));
    if (runs.empty()) {
      return;
    }
    std::ranges::sort(runs);
    PangoAttrList* attrs = pango_attr_list_copy(parsed);
    std::string text = pango_layout_get_text(layout);
    const int edge = static_cast<int>(kCodeEdge.size());
    // Replace the family after identifying <tt> runs and before inserting their padding.
    for (const auto& [start, end] : runs) {
      auto* family = pango_attr_family_new(monospace);
      family->start_index = static_cast<guint>(start);
      family->end_index = static_cast<guint>(end);
      pango_attr_list_change(attrs, family);
    }
    // Insert from the back so earlier offsets stay valid.
    for (const auto& [start, end] : std::views::reverse(runs)) {
      for (const int at : {end, start}) {
        text.insert(static_cast<std::size_t>(at), kCodeEdge);
        pango_attr_list_update(attrs, at, 0, edge);
      }
    }
    const int pad = static_cast<int>(std::lround(fontSizePx * kCodePadEm * PANGO_SCALE));
    PangoRectangle box{0, 0, pad, 0};
    for (std::size_t i = 0; i < runs.size(); ++i) {
      const int shift = static_cast<int>(i) * 2 * edge;
      for (const int at : {runs[i].first + shift, runs[i].second + shift + edge}) {
        PangoAttribute* shape = pango_attr_shape_new(&box, &box);
        shape->start_index = static_cast<guint>(at);
        shape->end_index = static_cast<guint>(at + edge);
        pango_attr_list_insert(attrs, shape);
      }
    }
    pango_layout_set_text(layout, text.data(), static_cast<int>(text.size()));
    pango_layout_set_attributes(layout, attrs);
    pango_attr_list_unref(attrs);
  }

  std::vector<std::pair<int, int>> inlineCodeRanges(PangoLayout* layout) {
    std::vector<int> edges;
    if (PangoAttrList* attrs = pango_layout_get_attributes(layout)) {
      GSList* list = pango_attr_list_get_attributes(attrs);
      for (GSList* it = list; it != nullptr; it = it->next) {
        const auto* attr = static_cast<PangoAttribute*>(it->data);
        if (attr->klass->type == PANGO_ATTR_SHAPE) {
          edges.push_back(static_cast<int>(attr->start_index));
        }
      }
      g_slist_free_full(list, reinterpret_cast<GDestroyNotify>(pango_attribute_destroy));
    }
    std::ranges::sort(edges);
    std::vector<std::pair<int, int>> ranges;
    for (std::size_t i = 0; i + 1 < edges.size(); i += 2) {
      ranges.emplace_back(edges[i], edges[i + 1] + static_cast<int>(kCodeEdge.size()));
    }
    return ranges;
  }

  void drawInlineCodeBackgrounds(
      cairo_t* cr, PangoLayoutLine* line, const std::vector<std::pair<int, int>>& ranges, const Color& ink,
      int layoutLeftPx, int topPx, int heightPx, float radiusScale
  ) {
    if (ranges.empty()) {
      return;
    }
    // One pixel off each side so code wrapped onto consecutive lines keeps separate backgrounds.
    const double top = topPx + 1;
    const double height = heightPx - 2;
    const double radius =
        static_cast<double>(pango_font_description_get_size(pango_layout_get_font_description(line->layout)))
        / PANGO_SCALE
        * kCodeRadiusEm
        * radiusScale;
    // Pango extends a range that runs past either end of the line to the layout edge; clamp it to the line.
    const int lineStart = pango_layout_line_get_start_index(line);
    const int lineEnd = lineStart + pango_layout_line_get_length(line);
    cairo_save(cr);
    cairo_set_source_rgba(cr, ink.r, ink.g, ink.b, kCodeTint);
    for (const auto& [codeStart, codeEnd] : ranges) {
      const int start = std::max(codeStart, lineStart);
      const int end = std::min(codeEnd, lineEnd);
      if (start >= end) {
        continue;
      }
      int* xs = nullptr;
      int count = 0;
      pango_layout_line_get_x_ranges(line, start, end, &xs, &count);
      // Pango returns one range per run (the padding edges are runs of their own); touching ranges form one box.
      std::vector<std::pair<int, int>> boxes;
      boxes.reserve(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        boxes.emplace_back(xs[2 * i], xs[(2 * i) + 1]);
      }
      g_free(xs);
      std::ranges::sort(boxes);
      for (std::size_t i = 0; i < boxes.size(); ++i) {
        auto [boxLeft, boxRight] = boxes[i];
        while (i + 1 < boxes.size() && boxes[i + 1].first <= boxRight + PANGO_SCALE) {
          boxRight = std::max(boxRight, boxes[++i].second);
        }
        const double left = layoutLeftPx + static_cast<double>(boxLeft) / PANGO_SCALE;
        const double width = static_cast<double>(boxRight - boxLeft) / PANGO_SCALE;
        if (width > 0) {
          roundedRect(cr, left, top, width, height, std::min({radius, height / 2, width / 2}));
          cairo_fill(cr);
        }
      }
    }
    cairo_restore(cr);
  }

} // namespace text
