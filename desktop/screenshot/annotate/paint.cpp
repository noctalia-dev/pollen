#include "screenshot/annotate/paint.h"

#include "render/core/color.h"
#include "screenshot/annotate/blur.h"
#include "screenshot/annotate/text_layout.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <pango/pangocairo.h>
#include <string>

namespace screenshot::annotate {
  namespace {

    constexpr double kHighlighterAlpha = 0.45;

    void setSourceColor(cairo_t* cr, const AnnotationColor& color, double alphaOverride) {
      cairo_set_source_rgba(cr, color.r, color.g, color.b, alphaOverride);
    }

    void drawPolyline(cairo_t* cr, const std::vector<AnnotationPoint>& points) {
      cairo_move_to(cr, points.front().x, points.front().y);
      for (std::size_t i = 1; i < points.size(); ++i) {
        cairo_line_to(cr, points[i].x, points[i].y);
      }
    }

    void appendQuadraticCurve(cairo_t* cr, AnnotationPoint start, AnnotationPoint control, AnnotationPoint end) {
      constexpr double kControlScale = 2.0 / 3.0;
      cairo_curve_to(
          cr, start.x + ((control.x - start.x) * kControlScale), start.y + ((control.y - start.y) * kControlScale),
          end.x + ((control.x - end.x) * kControlScale), end.y + ((control.y - end.y) * kControlScale), end.x, end.y
      );
    }

    void drawSmoothPolyline(cairo_t* cr, const std::vector<AnnotationPoint>& points) {
      if (points.size() < 3) {
        drawPolyline(cr, points);
        return;
      }

      AnnotationPoint current = points.front();
      cairo_move_to(cr, current.x, current.y);
      for (std::size_t i = 1; i + 1 < points.size(); ++i) {
        const AnnotationPoint end{
            .x = (points[i].x + points[i + 1].x) * 0.5,
            .y = (points[i].y + points[i + 1].y) * 0.5,
        };
        appendQuadraticCurve(cr, current, points[i], end);
        current = end;
      }
      appendQuadraticCurve(cr, current, points.back(), points.back());
    }

    void renderText(cairo_t* cr, const Annotation& annotation) {
      if (annotation.text.empty()) {
        return;
      }
      const TextMetrics metrics = textMetrics(annotation);
      PangoLayout* layout = pango_cairo_create_layout(cr);
      applyTextLayout(layout, annotation);
      cairo_move_to(cr, annotation.points.front().x + metrics.left, annotation.points.front().y + metrics.top);
      pango_cairo_show_layout(cr, layout);
      g_object_unref(layout);
    }

    void renderNumbering(cairo_t* cr, const Annotation& annotation) {
      const AnnotationPoint anchor = annotation.points.front();
      const double circleRadius = annotation.width / 2.0;
      cairo_arc(cr, anchor.x, anchor.y, circleRadius, 0.0, 2.0 * std::numbers::pi);
      cairo_fill(cr);

      Annotation label = annotation;
      label.width = annotation.width * 0.6;
      label.text = annotation.text.empty() ? std::string("?") : annotation.text;
      const TextMetrics metrics = textMetrics(label);

      const Color shade =
          readableTextColorForBackground(rgba(annotation.stroke.r, annotation.stroke.g, annotation.stroke.b));
      cairo_set_source_rgba(cr, shade.r, shade.g, shade.b, annotation.stroke.a);

      PangoLayout* layout = pango_cairo_create_layout(cr);
      applyTextLayout(layout, label);
      cairo_move_to(cr, anchor.x - (metrics.width / 2.0), anchor.y - (metrics.height / 2.0));
      pango_cairo_show_layout(cr, layout);
      g_object_unref(layout);
    }
  } // namespace

  void renderAnnotation(cairo_t* cr, const Annotation& annotation, cairo_surface_t* background, double scale) {
    if (annotation.points.empty()) {
      return;
    }

    cairo_new_path(cr);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_width(cr, annotation.width);
    setSourceColor(
        cr, annotation.stroke, annotation.tool == AnnotationTool::Highlighter ? kHighlighterAlpha : annotation.stroke.a
    );

    switch (annotation.tool) {
    case AnnotationTool::Move:
    case AnnotationTool::Eraser:
    case AnnotationTool::Crop:
      return;

    case AnnotationTool::Text:
      renderText(cr, annotation);
      return;

    case AnnotationTool::Numbering:
      renderNumbering(cr, annotation);
      return;

    case AnnotationTool::Highlighter: {
      const AnnotationPoint first = annotation.points.front();
      if (annotation.points.size() == 1) {
        cairo_rectangle(
            cr, first.x - (annotation.width / 4.0), first.y - (annotation.width / 2.0), annotation.width / 2.0,
            annotation.width
        );
        cairo_fill(cr);
        return;
      }
      cairo_set_line_cap(cr, CAIRO_LINE_CAP_SQUARE);
      drawPolyline(cr, annotation.points);
      cairo_stroke(cr);
      return;
    }

    case AnnotationTool::Blur:
      if (annotation.points.size() >= 2) {
        renderBlur(cr, annotation, background, scale);
      }
      return;

    case AnnotationTool::Rectangle:
    case AnnotationTool::Circle:
    case AnnotationTool::Line:
    case AnnotationTool::Arrow:
    case AnnotationTool::Brush:
      break;
    }

    if (annotationToolIsShape(annotation.tool) && annotation.points.size() >= 2) {
      const AnnotationPoint start = annotation.points.front();
      const AnnotationPoint end = annotation.points.back();
      const double left = std::min(start.x, end.x);
      const double top = std::min(start.y, end.y);
      const double rectWidth = std::abs(end.x - start.x);
      const double rectHeight = std::abs(end.y - start.y);

      switch (annotation.tool) {
      case AnnotationTool::Rectangle:
        cairo_rectangle(cr, left, top, rectWidth, rectHeight);
        break;
      case AnnotationTool::Circle: {
        const double radiusX = rectWidth / 2.0;
        const double radiusY = rectHeight / 2.0;
        cairo_save(cr);
        cairo_translate(cr, left + radiusX, top + radiusY);
        cairo_scale(cr, std::max(radiusX, 0.0001), std::max(radiusY, 0.0001));
        cairo_arc(cr, 0.0, 0.0, 1.0, 0.0, 2.0 * std::numbers::pi);
        cairo_restore(cr);
        break;
      }
      case AnnotationTool::Line:
        cairo_move_to(cr, start.x, start.y);
        cairo_line_to(cr, end.x, end.y);
        cairo_stroke(cr);
        return;
      case AnnotationTool::Arrow: {
        const double angle = std::atan2(end.y - start.y, end.x - start.x);
        const double headSize = std::max(12.0, annotation.width * 3.0);
        constexpr double kHeadSpread = std::numbers::pi / 6.0;
        cairo_move_to(cr, start.x, start.y);
        cairo_line_to(cr, end.x, end.y);
        cairo_stroke(cr);
        cairo_move_to(cr, end.x, end.y);
        cairo_line_to(
            cr, end.x - (headSize * std::cos(angle - kHeadSpread)), end.y - (headSize * std::sin(angle - kHeadSpread))
        );
        cairo_move_to(cr, end.x, end.y);
        cairo_line_to(
            cr, end.x - (headSize * std::cos(angle + kHeadSpread)), end.y - (headSize * std::sin(angle + kHeadSpread))
        );
        cairo_stroke(cr);
        return;
      }
      default:
        return;
      }

      if (annotation.fill.a > 0.0F) {
        setSourceColor(cr, annotation.fill, annotation.fill.a);
        cairo_fill_preserve(cr);
        setSourceColor(cr, annotation.stroke, annotation.stroke.a);
      }
      cairo_stroke(cr);
      return;
    }

    if (annotation.points.size() == 1) {
      const AnnotationPoint point = annotation.points.front();
      cairo_arc(cr, point.x, point.y, annotation.width / 2.0, 0.0, 2.0 * std::numbers::pi);
      cairo_fill(cr);
      return;
    }

    drawSmoothPolyline(cr, annotation.points);
    cairo_stroke(cr);
  }

  void renderAnnotations(
      cairo_t* cr, std::span<const Annotation> annotations, cairo_surface_t* background, double scale,
      std::optional<std::size_t> skipIndex
  ) {
    for (std::size_t i = 0; i < annotations.size(); ++i) {
      if (skipIndex.has_value() && *skipIndex == i) {
        continue;
      }
      renderAnnotation(cr, annotations[i], background, scale);
    }
  }

} // namespace screenshot::annotate
