#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

struct WidgetTransformBounds {
  float scaledWidth = 0.0F;
  float scaledHeight = 0.0F;
  float aabbWidth = 0.0F;
  float aabbHeight = 0.0F;
  float left = 0.0F;
  float top = 0.0F;
};

struct WidgetTransformClampResult {
  float cx = 0.0F;
  float cy = 0.0F;
};

inline WidgetTransformBounds
computeWidgetTransformBounds(float cx, float cy, float width, float height, float scale, float rotationRad) {
  WidgetTransformBounds bounds;
  const float clampedScale = std::max(0.01F, scale);
  const float scaledWidth = std::max(1.0F, width * clampedScale);
  const float scaledHeight = std::max(1.0F, height * clampedScale);
  const float cosTheta = std::cos(rotationRad);
  const float sinTheta = std::sin(rotationRad);

  bounds.scaledWidth = scaledWidth;
  bounds.scaledHeight = scaledHeight;
  bounds.aabbWidth = std::abs(scaledWidth * cosTheta) + std::abs(scaledHeight * sinTheta);
  bounds.aabbHeight = std::abs(scaledWidth * sinTheta) + std::abs(scaledHeight * cosTheta);
  bounds.left = cx - bounds.aabbWidth * 0.5F;
  bounds.top = cy - bounds.aabbHeight * 0.5F;
  return bounds;
}

struct WidgetTransformClippedGeometry {
  std::uint32_t surfaceWidth = 1;
  std::uint32_t surfaceHeight = 1;
  std::int32_t marginLeft = 0;
  std::int32_t marginTop = 0;
  float contentOffsetX = 0.0F;
  float contentOffsetY = 0.0F;
};

inline WidgetTransformClippedGeometry computeClippedWidgetSurfaceGeometry(
    WidgetTransformClampResult center, const WidgetTransformBounds& bounds, float outputWidth, float outputHeight
) {
  const float halfW = bounds.aabbWidth * 0.5F;
  const float halfH = bounds.aabbHeight * 0.5F;
  // Round both edges outwards so a fractional origin never crops a pixel (desktop-widget-layout).
  const float left = std::floor(std::max(0.0F, center.cx - halfW));
  const float top = std::floor(std::max(0.0F, center.cy - halfH));
  const float right = std::ceil(std::min(outputWidth, center.cx + halfW));
  const float bottom = std::ceil(std::min(outputHeight, center.cy + halfH));
  return {
      .surfaceWidth = static_cast<std::uint32_t>(right - left),
      .surfaceHeight = static_cast<std::uint32_t>(bottom - top),
      .marginLeft = static_cast<std::int32_t>(left),
      .marginTop = static_cast<std::int32_t>(top),
      .contentOffsetX = center.cx - left,
      .contentOffsetY = center.cy - top,
  };
}
