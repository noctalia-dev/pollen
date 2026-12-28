#pragma once

#include "screenshot/annotate/annotation_types.h"
#include "screenshot/annotate/tools.h"

#include <string>
#include <vector>

namespace screenshot::annotate {

  struct Annotation {
    AnnotationTool tool = AnnotationTool::Brush;
    double width = 6.0; // logical px; Text: font px; Numbering: circle diameter
    AnnotationColor stroke{};
    AnnotationColor fill{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F}; // Rectangle/Circle; a == 0 means no fill
    std::vector<AnnotationPoint> points;
    std::string text;       // Text: content; Numbering: label
    std::string fontFamily; // Text, Numbering
  };

} // namespace screenshot::annotate
