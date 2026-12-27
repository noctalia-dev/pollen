#pragma once

#include "render/core/mat3.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

inline bool isUnitAxisAligned(const Mat3& transform) {
  constexpr float kAxisAlignedEpsilon = 0.0001F;
  return std::abs(std::abs(transform.m[0]) - 1.0F) <= kAxisAlignedEpsilon
      && std::abs(std::abs(transform.m[4]) - 1.0F) <= kAxisAlignedEpsilon
      && std::abs(transform.m[1]) <= kAxisAlignedEpsilon
      && std::abs(transform.m[3]) <= kAxisAlignedEpsilon;
}

// Centering puts many edges on exact halves. The bias sends them all the same way: float error would otherwise pick a
// side per position, and std::round flips direction at zero.
inline float roundBufferPixel(float devicePosition) {
  constexpr float kHalfBias = 1.0F / 256.0F;
  return std::floor(devicePosition + 0.5F + kHalfBias);
}

// Wayland buffer scales are >= 1; the clamp also guards against a zero scale.
inline float snapToBufferPixel(float value, float scale) {
  const float safeScale = std::max(1.0F, scale);
  return roundBufferPixel(value * safeScale) / safeScale;
}

inline float floorToBufferPixel(float value, float scale) {
  const float safeScale = std::max(1.0F, scale);
  return std::floor(value * safeScale) / safeScale;
}

inline float ceilToBufferPixel(float value, float scale) {
  const float safeScale = std::max(1.0F, scale);
  return std::ceil(value * safeScale) / safeScale;
}

// Snaps both edges of [origin, origin + sign * extent] to buffer pixels and returns the extent between them, so
// abutting spans share an edge. Spans under half a buffer pixel stay unsnapped; others keep at least one pixel.
inline float snapSpanToBufferPixels(float origin, float extent, float sign, float scale) {
  if (extent * scale < 0.5F) {
    return extent;
  }
  const float startDev = roundBufferPixel(origin * scale);
  const float endDev = roundBufferPixel((origin + sign * extent) * scale);
  return std::max(1.0F, std::abs(endDev - startDev)) / scale;
}

inline void hashCombine(std::uint64_t& seed, std::uint64_t v) {
  seed ^= v + 0x9E3779B97F4A7C15ULL + (seed << 12) + (seed >> 4);
}
