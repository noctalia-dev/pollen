#pragma once

#include "screenshot/annotate/annotation.h"

#include <vector>

namespace screenshot::annotate {

  // Bounds include the stroke width and, for Arrow, the head. Text measures through
  // measureText (text_layout.h).
  AnnotationRect annotationBounds(const Annotation& annotation);
  bool annotationIntersectsSegment(const Annotation& annotation, AnnotationPoint a, AnnotationPoint b, double radius);
  AnnotationPoint snapAngle45(AnnotationPoint start, AnnotationPoint end);
  AnnotationPoint snapSquare(AnnotationPoint start, AnnotationPoint end);
  // Bounds of the last few freehand points, the stretch a newly appended point repaints.
  AnnotationRect freehandTailBounds(const std::vector<AnnotationPoint>& points, double width);
  // Drops each point that deviates less than `tolerance` from the line between its neighbours
  // without reversing direction. Returns true when any point was removed.
  bool simplifyFreehandPoints(std::vector<AnnotationPoint>& points, double tolerance);
  AnnotationRect unionRect(const AnnotationRect& a, const AnnotationRect& b);

} // namespace screenshot::annotate
