#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <utility>

namespace wallpaper::mosaic {

  // Neighbor centers are one pitch apart in all six directions.
  // The shader and pointer hit test use the same unit-width hexagon.
  constexpr float rowSpacing = std::numbers::sqrt3_v<float> / 2;
  constexpr float halfHeight = 1 / std::numbers::sqrt3_v<float>;
  constexpr float imageInset = 0.04F;
  constexpr float liftScale = 1.08F;
  // Keep the entire enlarged photo clickable without moving the hit boundary during a transition.
  constexpr float hitRadius = (0.5F - imageInset) * liftScale;
  static_assert(hitRadius < 0.5F);
  constexpr float verticalMargin = halfHeight * liftScale + 0.07F;

  struct Cell {
    float x;
    float y;

    bool contains(float px, float py, float pitch) const {
      const float u = std::abs(px - x);
      const float v = std::abs(py - y);
      return std::max(u, 0.5F * u + rowSpacing * v) <= hitRadius * pitch;
    }
  };

  struct Frame {
    Cell center;
    float pitch;
    float opacity = 1;

    Frame towards(const Frame& to, float t) const {
      return {
          {std::lerp(center.x, to.center.x, t), std::lerp(center.y, to.center.y, t)},
          std::lerp(pitch, to.pitch, t),
          std::lerp(opacity, to.opacity, t)
      };
    }
  };

  struct Layout {
    std::size_t count = 0;
    std::size_t columns = 1;
    float width = 0;
    float pitch = 0;
    float firstY = 0;
    float height = 0;

    // Alternate N cells with N-1 inset by half a pitch.
    std::size_t start(std::size_t row) const { return row * columns - row / 2; }
    std::size_t rowOf(std::size_t index) const {
      const auto pair = columns * 2 - 1;
      return (index / pair) * 2 + (index % pair >= columns ? 1 : 0);
    }
    std::size_t rows() const { return count == 0 ? 0 : rowOf(count - 1) + 1; }
    std::size_t rowSize(std::size_t row) const { return std::min(count, start(row + 1)) - start(row); }
    // A short final row stays on the lattice so its sides still match the row above.
    std::size_t trim(std::size_t row) const { return (columns - row % 2 - rowSize(row)) / 2; }

    Cell cell(std::size_t index) const {
      const auto row = rowOf(index);
      const auto column = index - start(row) + trim(row);
      const float center = static_cast<float>(columns - 1 - row % 2) * 0.5F;
      return {
          width / 2 + (static_cast<float>(column) - center) * pitch,
          firstY + static_cast<float>(row) * rowSpacing * pitch
      };
    }

    std::pair<std::size_t, std::size_t> visible(float offset, float viewport) const {
      if (count == 0 || pitch <= 0) {
        return {};
      }
      // Include a row beyond either edge so scrolling can reuse decoded images.
      const auto rowAt = [&](float y) {
        return static_cast<std::size_t>(std::max(0.0F, std::floor((y - firstY) / (rowSpacing * pitch))));
      };
      const auto first = rowAt(offset);
      return {std::min(count, start(first > 0 ? first - 1 : 0)), std::min(count, start(rowAt(offset + viewport) + 3))};
    }

    std::optional<std::size_t> neighbor(std::size_t index, int dx, int dy) const {
      if (index >= count) {
        return {};
      }
      const auto row = rowOf(index);
      if (dx < 0 && index > start(row)) {
        return index - 1;
      }
      if (dx > 0 && index + 1 < start(row) + rowSize(row)) {
        return index + 1;
      }
      if (dy == 0 || (dy < 0 && row == 0) || (dy > 0 && row + 1 >= rows())) {
        return {};
      }
      const auto next = dy < 0 ? row - 1 : row + 1;
      // Preserve the column through alternating rows, including a partial final row.
      const auto column = index - start(row) + trim(row);
      return start(next) + std::min(column > trim(next) ? column - trim(next) : 0, rowSize(next) - 1);
    }
  };

  inline Layout arrange(float width, float viewport, std::size_t count, float scale) {
    if (!count || width <= 0 || viewport <= 0) {
      return {.width = width, .height = viewport};
    }
    Layout result{.count = count, .width = width};
    const float preferred = std::clamp(viewport / 3.05F, 184 * scale, 320 * scale);
    const auto columns = std::max<std::size_t>(2, static_cast<std::size_t>(std::round(width / preferred)));
    result.columns = std::min(columns, count);
    // Balance small collections. With just two rows, give the inset row
    // almost as many pictures as the first instead of stranding one below.
    if (result.rows() == 2) {
      result.columns = (count + 2) / 2;
    } else if (result.rows() > 2 && columns > 3) {
      const auto last = result.rowSize(result.rows() - 1);
      if (last * 2 < columns) {
        --result.columns;
        if (result.rowSize(result.rows() - 1) <= last) {
          ++result.columns;
        }
      }
    }
    result.pitch = std::min(
        {width / (static_cast<float>(result.columns) + 0.12F), viewport / (2 * verticalMargin), preferred * 1.55F}
    );
    const float span = static_cast<float>(result.rows() - 1) * rowSpacing;
    // Avoid a nearly empty scroll range when the full set is just a little too tall.
    const float extent = (span + 2 * verticalMargin) * result.pitch;
    if (extent > viewport && extent < viewport * 1.12F) {
      result.pitch *= viewport / extent;
    }
    result.height = std::max(viewport, (span + 2 * verticalMargin) * result.pitch);
    result.firstY = (result.height - span * result.pitch) / 2;
    return result;
  }
} // namespace wallpaper::mosaic
