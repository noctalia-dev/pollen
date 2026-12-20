#include "screenshot/annotate/geometry.h"

#include "screenshot/annotate/text_layout.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace screenshot::annotate {

  namespace {

    double distanceToSegment(double px, double py, double x0, double y0, double x1, double y1) {
      const double dx = x1 - x0;
      const double dy = y1 - y0;
      const double lengthSquared = (dx * dx) + (dy * dy);
      if (lengthSquared <= 0.0001) {
        return std::hypot(px - x0, py - y0);
      }
      const double t = std::clamp((((px - x0) * dx) + ((py - y0) * dy)) / lengthSquared, 0.0, 1.0);
      return std::hypot(px - (x0 + (t * dx)), py - (y0 + (t * dy)));
    }

    // Liang-Barsky segment/rect overlap.
    bool segmentIntersectsRect(
        double x0, double y0, double x1, double y1, double left, double top, double right, double bottom
    ) {
      if ((x0 >= left && x0 <= right && y0 >= top && y0 <= bottom)
          || (x1 >= left && x1 <= right && y1 >= top && y1 <= bottom)) {
        return true;
      }

      const double dx = x1 - x0;
      const double dy = y1 - y0;
      double t0 = 0.0;
      double t1 = 1.0;

      if (std::abs(dx) < 0.0001) {
        if (x0 < left || x0 > right) {
          return false;
        }
      } else {
        double txMin = (left - x0) / dx;
        double txMax = (right - x0) / dx;
        if (txMin > txMax) {
          std::swap(txMin, txMax);
        }
        t0 = std::max(t0, txMin);
        t1 = std::min(t1, txMax);
        if (t0 > t1) {
          return false;
        }
      }

      if (std::abs(dy) < 0.0001) {
        if (y0 < top || y0 > bottom) {
          return false;
        }
      } else {
        double tyMin = (top - y0) / dy;
        double tyMax = (bottom - y0) / dy;
        if (tyMin > tyMax) {
          std::swap(tyMin, tyMax);
        }
        t0 = std::max(t0, tyMin);
        t1 = std::min(t1, tyMax);
        if (t0 > t1) {
          return false;
        }
      }

      return true;
    }

    AnnotationRect shapeRect(const Annotation& annotation) {
      const AnnotationPoint start = annotation.points.front();
      const AnnotationPoint end = annotation.points.back();
      return AnnotationRect{
          .x = std::min(start.x, end.x),
          .y = std::min(start.y, end.y),
          .width = std::abs(end.x - start.x),
          .height = std::abs(end.y - start.y),
      };
    }

    // True when `candidate` deviates less than `tolerance` from the anchor..next segment and
    // does not reverse direction, so it can be replaced by `next` instead of appended.
    bool canSimplifyPoint(AnnotationPoint anchor, AnnotationPoint candidate, AnnotationPoint next, double tolerance) {
      const double segmentX = next.x - anchor.x;
      const double segmentY = next.y - anchor.y;
      const double segmentLength = std::hypot(segmentX, segmentY);
      const double incomingX = candidate.x - anchor.x;
      const double incomingY = candidate.y - anchor.y;
      const double outgoingX = next.x - candidate.x;
      const double outgoingY = next.y - candidate.y;

      if (segmentLength <= 0.0001 || ((incomingX * outgoingX) + (incomingY * outgoingY)) < 0.0) {
        return false;
      }

      const double deviation =
          std::abs((segmentX * (anchor.y - candidate.y)) - ((anchor.x - candidate.x) * segmentY)) / segmentLength;
      return deviation <= tolerance;
    }

  } // namespace

  AnnotationRect annotationBounds(const Annotation& annotation) {
    if (annotation.points.empty()) {
      return AnnotationRect{};
    }

    const double halfWidth = annotation.width / 2.0;

    if (annotation.tool == AnnotationTool::Numbering) {
      const AnnotationPoint anchor = annotation.points.front();
      return AnnotationRect{
          .x = anchor.x - halfWidth,
          .y = anchor.y - halfWidth,
          .width = annotation.width,
          .height = annotation.width,
      };
    }

    if (annotation.tool == AnnotationTool::Text) {
      return measureText(annotation);
    }

    if (annotation.tool == AnnotationTool::Blur && annotation.points.size() >= 2) {
      return shapeRect(annotation);
    }

    double minX = annotation.points.front().x;
    double minY = annotation.points.front().y;
    double maxX = minX;
    double maxY = minY;
    for (const auto& point : annotation.points) {
      minX = std::min(minX, point.x);
      minY = std::min(minY, point.y);
      maxX = std::max(maxX, point.x);
      maxY = std::max(maxY, point.y);
    }

    // The arrow head extends past the end point, so grow the box by its reach.
    if (annotation.tool == AnnotationTool::Arrow && annotation.points.size() >= 2) {
      const double head = std::max(12.0, annotation.width * 3.0);
      minX -= head;
      minY -= head;
      maxX += head;
      maxY += head;
    }

    return AnnotationRect{
        .x = minX - halfWidth,
        .y = minY - halfWidth,
        .width = (maxX - minX) + annotation.width,
        .height = (maxY - minY) + annotation.width,
    };
  }

  bool annotationIntersectsSegment(const Annotation& annotation, AnnotationPoint a, AnnotationPoint b, double radius) {
    if (annotation.points.empty()) {
      return false;
    }

    const double reach = radius + (annotation.width / 2.0);

    if (annotation.tool == AnnotationTool::Text) {
      if (annotation.text.empty()) {
        return false;
      }
      const AnnotationRect box = measureText(annotation);
      return segmentIntersectsRect(
          a.x, a.y, b.x, b.y, box.x - radius, box.y - radius, box.x + box.width + radius, box.y + box.height + radius
      );
    }

    if (annotation.tool == AnnotationTool::Numbering) {
      const AnnotationPoint center = annotation.points.front();
      return distanceToSegment(center.x, center.y, a.x, a.y, b.x, b.y) <= reach;
    }

    if (annotationToolIsShape(annotation.tool) && annotation.points.size() >= 2) {
      const AnnotationPoint start = annotation.points.front();
      const AnnotationPoint end = annotation.points.back();
      const double left = std::min(start.x, end.x);
      const double right = std::max(start.x, end.x);
      const double top = std::min(start.y, end.y);
      const double bottom = std::max(start.y, end.y);

      switch (annotation.tool) {
      case AnnotationTool::Line:
      case AnnotationTool::Arrow:
        return distanceToSegment(start.x, start.y, a.x, a.y, b.x, b.y) <= reach
            || distanceToSegment(end.x, end.y, a.x, a.y, b.x, b.y) <= reach
            || distanceToSegment(a.x, a.y, start.x, start.y, end.x, end.y) <= reach
            || distanceToSegment(b.x, b.y, start.x, start.y, end.x, end.y) <= reach;
      case AnnotationTool::Blur:
        return segmentIntersectsRect(a.x, a.y, b.x, b.y, left, top, right, bottom);
      case AnnotationTool::Rectangle: {
        const std::array<AnnotationPoint, 2> probes{a, b};
        return std::ranges::any_of(probes, [&](const auto& probe) {
          return distanceToSegment(probe.x, probe.y, left, top, right, top) <= reach
              || distanceToSegment(probe.x, probe.y, right, top, right, bottom) <= reach
              || distanceToSegment(probe.x, probe.y, right, bottom, left, bottom) <= reach
              || distanceToSegment(probe.x, probe.y, left, bottom, left, top) <= reach;
        });
      }
      case AnnotationTool::Circle: {
        const double centerX = (start.x + end.x) / 2.0;
        const double centerY = (start.y + end.y) / 2.0;
        const double radiusX = std::max(std::abs(end.x - start.x) / 2.0, 0.0001);
        const double radiusY = std::max(std::abs(end.y - start.y) / 2.0, 0.0001);
        const std::array<AnnotationPoint, 2> probes{a, b};
        return std::ranges::any_of(probes, [&](const auto& probe) {
          const double nx = (probe.x - centerX) / radiusX;
          const double ny = (probe.y - centerY) / radiusY;
          const double distance = std::abs(std::hypot(nx, ny) - 1.0) * std::min(radiusX, radiusY);
          return distance <= reach;
        });
      }
      default:
        break;
      }
    }

    return std::ranges::any_of(annotation.points, [&](const auto& point) {
      return distanceToSegment(point.x, point.y, a.x, a.y, b.x, b.y) <= reach;
    });
  }

  AnnotationPoint snapAngle45(AnnotationPoint start, AnnotationPoint end) {
    const double dx = end.x - start.x;
    const double dy = end.y - start.y;
    if (std::abs(dx) < 0.0001 && std::abs(dy) < 0.0001) {
      return end;
    }
    constexpr double kStep = std::numbers::pi / 4.0;
    const double distance = std::hypot(dx, dy);
    const double angle = std::round(std::atan2(dy, dx) / kStep) * kStep;
    return AnnotationPoint{
        .x = start.x + (std::cos(angle) * distance),
        .y = start.y + (std::sin(angle) * distance),
    };
  }

  AnnotationPoint snapSquare(AnnotationPoint start, AnnotationPoint end) {
    const double dx = end.x - start.x;
    const double dy = end.y - start.y;
    if (std::abs(dx) < 0.0001 && std::abs(dy) < 0.0001) {
      return end;
    }
    const double side = std::max(std::abs(dx), std::abs(dy));
    return AnnotationPoint{
        .x = start.x + (dx < 0.0 ? -side : side),
        .y = start.y + (dy < 0.0 ? -side : side),
    };
  }

  AnnotationRect freehandTailBounds(const std::vector<AnnotationPoint>& points, double width) {
    if (points.empty()) {
      return AnnotationRect{};
    }

    const std::size_t first = points.size() > 3 ? points.size() - 3 : 0;
    double left = points[first].x;
    double top = points[first].y;
    double right = left;
    double bottom = top;
    for (std::size_t i = first + 1; i < points.size(); ++i) {
      left = std::min(left, points[i].x);
      top = std::min(top, points[i].y);
      right = std::max(right, points[i].x);
      bottom = std::max(bottom, points[i].y);
    }

    const double halfWidth = width / 2.0;
    return AnnotationRect{
        .x = left - halfWidth,
        .y = top - halfWidth,
        .width = (right - left) + width,
        .height = (bottom - top) + width,
    };
  }

  bool simplifyFreehandPoints(std::vector<AnnotationPoint>& points, double tolerance) {
    if (points.size() < 3) {
      return false;
    }

    const std::size_t originalSize = points.size();
    std::size_t candidate = 1;
    for (std::size_t next = 2; next < points.size(); ++next) {
      if (canSimplifyPoint(points[candidate - 1], points[candidate], points[next], tolerance)) {
        points[candidate] = points[next];
      } else {
        ++candidate;
        points[candidate] = points[next];
      }
    }
    points.resize(candidate + 1);
    return points.size() != originalSize;
  }

  AnnotationRect unionRect(const AnnotationRect& a, const AnnotationRect& b) {
    if (a.width <= 0.0 || a.height <= 0.0) {
      return b;
    }
    if (b.width <= 0.0 || b.height <= 0.0) {
      return a;
    }
    const double left = std::min(a.x, b.x);
    const double top = std::min(a.y, b.y);
    const double right = std::max(a.x + a.width, b.x + b.width);
    const double bottom = std::max(a.y + a.height, b.y + b.height);
    return AnnotationRect{.x = left, .y = top, .width = right - left, .height = bottom - top};
  }

} // namespace screenshot::annotate
