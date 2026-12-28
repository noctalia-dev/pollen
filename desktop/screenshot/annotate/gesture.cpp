#include "screenshot/annotate/gesture.h"

#include "screenshot/annotate/geometry.h"
#include "screenshot/annotate/output_surface.h"
#include "shell/wayland/layer_surface.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace screenshot::annotate {
  namespace {

    constexpr float kSemiFillAlpha = 0.3F;
    constexpr double kMoveHitTolerance = 8.0;
    constexpr double kFreehandMinDistance = 2.5;
    constexpr double kFreehandSimplifyTolerance = 0.75;
    constexpr AnnotationColor kNoFill{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};

  } // namespace

  CanvasGesture::CanvasGesture(RedrawCallback redrawActive) : m_redrawActive(std::move(redrawActive)) {}

  void CanvasGesture::reset() noexcept {
    m_active = false;
    m_surface = nullptr;
    m_moveIndex.reset();
    m_cropDragging = false;
  }

  void CanvasGesture::cancel(Document& document) {
    if (!active()) {
      return;
    }
    OutputSurface& surface = *m_surface;
    reset();
    document.discardInteraction();
    surface.layers().invalidateCommitted();
    m_redrawActive(surface);
    surface.updateCropVisuals(document.crop());
    surface.layer().requestUpdateOnly();
  }

  const Annotation* CanvasGesture::target(Document& document) const {
    if (m_moveIndex.has_value() && *m_moveIndex < document.annotations().size()) {
      return &document.annotations()[*m_moveIndex];
    }
    return document.active();
  }

  std::optional<std::size_t> CanvasGesture::press(
      OutputSurface& surface, Document& document, const AnnotationToolState& tools, const std::string& fontFamily,
      AnnotationPoint point
  ) {
    const AnnotationTool tool = tools.tool;
    const std::size_t index = annotationToolIndex(tool);
    const double width = tools.width[index];
    const AnnotationColor color = tools.color[index];

    m_surface = &surface;
    m_last = point;
    m_moved = false;
    m_moveIndex.reset();
    m_cropDragging = false;

    std::optional<std::size_t> textIndex;
    switch (tool) {
    case AnnotationTool::Move: {
      // Screen-space hit tolerance stays constant regardless of zoom.
      const auto hit = document.hitTest(point, kMoveHitTolerance / surface.view().zoom);
      if (!hit.has_value()) {
        m_surface = nullptr;
        return std::nullopt;
      }
      document.beginInteraction();
      m_moveIndex = hit;
      m_active = true;
      surface.layers().invalidateCommitted();
      m_redrawActive(surface);
      break;
    }
    case AnnotationTool::Eraser:
      document.beginInteraction();
      m_active = true;
      if (document.eraseAlong(point, point, width / 2.0) > 0) {
        surface.layers().invalidateCommitted();
      }
      break;
    case AnnotationTool::Crop:
      m_active = true;
      m_cropDragging = true;
      m_cropStart = point;
      document.setCrop(std::nullopt);
      surface.layers().markCommittedCurrent(document.generation());
      surface.updateCropVisuals(document.crop());
      break;
    case AnnotationTool::Text:
      document.beginInteraction();
      m_active = true;
      document.push(
          Annotation{
              .tool = AnnotationTool::Text,
              .width = width,
              .stroke = color,
              .fill = kNoFill,
              .points = {point},
              .text = {},
              .fontFamily = fontFamily,
          }
      );
      textIndex = document.annotations().size() - 1;
      break;
    case AnnotationTool::Numbering: {
      document.beginInteraction();
      const auto count = std::ranges::count_if(document.annotations(), [](const Annotation& annotation) {
        return annotation.tool == AnnotationTool::Numbering;
      });
      const Annotation& added = document.push(
          Annotation{
              .tool = AnnotationTool::Numbering,
              .width = width,
              .stroke = color,
              .fill = kNoFill,
              .points = {point},
              .text = std::to_string(count + 1),
              .fontFamily = fontFamily,
          }
      );
      surface.layers().foldIntoCommitted(added);
      document.endInteraction();
      surface.layers().markCommittedCurrent(document.generation());
      m_active = false;
      m_surface = nullptr;
      break;
    }
    default: {
      document.beginInteraction();
      m_active = true;
      AnnotationColor fill = kNoFill;
      const bool shape = tool == AnnotationTool::Rectangle || tool == AnnotationTool::Circle;
      if (shape && tools.fill != AnnotationFillMode::Off) {
        fill = color;
        if (tools.fill == AnnotationFillMode::Semi) {
          fill.a = kSemiFillAlpha;
        }
      }
      std::vector<AnnotationPoint> points{point};
      if (annotationToolIsShape(tool)) {
        points.push_back(point);
      }
      document.push(
          Annotation{
              .tool = tool,
              .width = width,
              .stroke = color,
              .fill = fill,
              .points = std::move(points),
              .text = {},
              .fontFamily = {},
          }
      );
      m_redrawActive(surface);
      break;
    }
    }
    surface.layer().requestUpdateOnly();
    return textIndex;
  }

  void CanvasGesture::motion(
      OutputSurface& surface, Document& document, const AnnotationToolState& tools, AnnotationPoint point,
      bool shiftHeld
  ) {
    if (m_moveIndex.has_value()) {
      document.offset(*m_moveIndex, point.x - m_last.x, point.y - m_last.y);
      m_last = point;
      m_moved = true;
      surface.layers().invalidateCommitted();
      surface.layers().queueActiveRedraw(std::nullopt);
    } else if (tools.tool == AnnotationTool::Eraser) {
      if (document.eraseAlong(m_last, point, tools.width[annotationToolIndex(AnnotationTool::Eraser)] / 2.0) > 0) {
        surface.layers().invalidateCommitted();
      }
      m_last = point;
    } else if (m_cropDragging) {
      document.setCrop(
          AnnotationRect{
              .x = std::min(m_cropStart.x, point.x),
              .y = std::min(m_cropStart.y, point.y),
              .width = std::abs(point.x - m_cropStart.x),
              .height = std::abs(point.y - m_cropStart.y),
          }
      );
      surface.layers().markCommittedCurrent(document.generation());
      m_last = point;
      surface.updateCropVisuals(document.crop());
    } else {
      Annotation* active = document.active();
      if (active == nullptr) {
        return;
      }
      std::optional<AnnotationRect> changedBounds;
      if (annotationToolIsShape(active->tool)) {
        AnnotationPoint end = point;
        if (shiftHeld && !active->points.empty()) {
          const AnnotationPoint start = active->points.front();
          end = (active->tool == AnnotationTool::Line || active->tool == AnnotationTool::Arrow)
              ? snapAngle45(start, point)
              : snapSquare(start, point);
        }
        if (active->points.size() < 2) {
          active->points.push_back(end);
        } else {
          active->points.back() = end;
        }
      } else if (active->points.empty()) {
        active->points.push_back(point);
      } else {
        const AnnotationPoint last = active->points.back();
        if (std::hypot(point.x - last.x, point.y - last.y) < kFreehandMinDistance) {
          return;
        }
        active->points.push_back(point);
        changedBounds = freehandTailBounds(active->points, active->width);
      }
      document.touch();
      m_last = point;
      surface.layers().queueActiveRedraw(changedBounds);
    }

    surface.layer().requestUpdateOnly();
  }

  void CanvasGesture::release(Document& document, const AnnotationToolState& tools) {
    if (!active()) {
      return;
    }
    OutputSurface& surface = *m_surface;

    if (m_moveIndex.has_value()) {
      if (m_moved) {
        document.endInteraction();
      } else {
        document.discardInteraction();
      }
      reset();
      surface.layers().invalidateCommitted();
      m_redrawActive(surface);
    } else if (m_cropDragging) {
      reset();
      if (const auto crop = document.crop(); crop.has_value() && (crop->width < 2.0 || crop->height < 2.0)) {
        document.setCrop(std::nullopt);
      }
      surface.layers().markCommittedCurrent(document.generation());
      surface.updateCropVisuals(document.crop());
    } else if (tools.tool == AnnotationTool::Eraser) {
      document.endInteraction();
      reset();
    } else {
      if (Annotation* active = document.active(); active != nullptr) {
        if (annotationToolIsFreehand(active->tool)
            && simplifyFreehandPoints(active->points, kFreehandSimplifyTolerance)) {
          document.touch();
        }
        surface.layers().foldIntoCommitted(*active);
      }
      document.endInteraction();
      reset();
      surface.layers().markCommittedCurrent(document.generation());
      m_redrawActive(surface);
    }

    surface.layer().requestUpdateOnly();
  }

} // namespace screenshot::annotate
