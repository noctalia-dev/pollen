#pragma once

namespace screenshot::annotate {

  struct AnnotationPoint {
    double x = 0.0;
    double y = 0.0;
  };

  struct AnnotationColor {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
    float a = 1.0F;

    bool operator==(const AnnotationColor&) const = default;
  };

  struct AnnotationRect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
  };

} // namespace screenshot::annotate
