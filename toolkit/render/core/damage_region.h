#pragma once

#include "render/backend/render_backend.h"
#include "render/core/mat3.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

// Buffer-pixel rectangle with top-left origin. Empty when width <= 0 || height <= 0.
struct BufferRect {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t width = 0;
  std::int32_t height = 0;

  bool empty() const noexcept { return width <= 0 || height <= 0; }
  std::int32_t right() const noexcept { return x + width; }
  std::int32_t bottom() const noexcept { return y + height; }
  std::int64_t area() const noexcept {
    return empty() ? 0 : static_cast<std::int64_t>(width) * static_cast<std::int64_t>(height);
  }

  bool intersects(const BufferRect& other) const noexcept {
    return !empty()
        && !other.empty()
        && x < other.right()
        && right() > other.x
        && y < other.bottom()
        && bottom() > other.y;
  }

  bool touchesOrIntersects(const BufferRect& other) const noexcept {
    return !empty()
        && !other.empty()
        && x <= other.right()
        && right() >= other.x
        && y <= other.bottom()
        && bottom() >= other.y;
  }

  BufferRect intersect(const BufferRect& other) const noexcept;
  BufferRect unite(const BufferRect& other) const noexcept;
  RenderScissor toGlScissor(std::uint32_t bufferHeight) const noexcept;

  bool operator==(const BufferRect& other) const noexcept = default;
};

// Pairwise-disjoint set of buffer-pixel damage rectangles clamped to a surface.
class DamageRegion {
public:
  static constexpr std::size_t kMaxRects = 8;
  static constexpr float kFullDamageAreaRatio = 0.70F;

  void clear() noexcept { m_rects.clear(); }
  bool empty() const noexcept { return m_rects.empty(); }
  const std::vector<BufferRect>& rects() const noexcept { return m_rects; }

  void add(BufferRect rect, std::uint32_t surfaceW, std::uint32_t surfaceH);
  void unite(const DamageRegion& other, std::uint32_t surfaceW, std::uint32_t surfaceH);
  void setFull(std::uint32_t surfaceW, std::uint32_t surfaceH);
  bool isFull(std::uint32_t surfaceW, std::uint32_t surfaceH) const noexcept;
  void promoteToFullIfDense(std::uint32_t surfaceW, std::uint32_t surfaceH);
  void appendGlScissors(std::uint32_t bufferHeight, std::vector<RenderScissor>& out) const;

private:
  std::vector<BufferRect> m_rects;
};

struct PaintSnapshotEntry {
  std::uint64_t instanceKey = 0;
  std::uint64_t paintVersion = 0;
  BufferRect bufferBounds{};
  BufferRect clipRect{};
  Mat3 worldTransform = Mat3::identity();
  float nodeWidth = 0.0F;
  float nodeHeight = 0.0F;
  float effectiveOpacity = 1.0F;
  bool hasClip = false;

  bool matchesVisualState(const PaintSnapshotEntry& other) const noexcept;
};

// Computes buffer-space damage between two snapshots sorted ascending by instanceKey.
DamageRegion diffPaintSnapshots(
    const std::vector<PaintSnapshotEntry>& prevSorted, const std::vector<PaintSnapshotEntry>& currSorted,
    std::uint32_t surfaceW, std::uint32_t surfaceH
);

struct DamageVisualizerEntry {
  BufferRect rect{};
  std::chrono::steady_clock::time_point createdAt;
};

// Per-RenderTarget damage history, previous-frame paint snapshot, and visualizer fade state.
class TargetDamageState {
public:
  static constexpr std::size_t kMaxBufferAge = 4;

  void invalidateAll() noexcept;

  bool needsFullDamage(
      std::uint32_t surfaceW, std::uint32_t surfaceH, float contentScale, float textScale,
      std::uint64_t textMetricsGeneration
  ) const noexcept;

  DamageRegion computePaintDamage(
      const DamageRegion& surfaceDamage, std::int32_t bufferAge, std::uint32_t surfaceW, std::uint32_t surfaceH
  ) const;

  void recordPresentedFrame(
      const DamageRegion& surfaceDamage, std::vector<PaintSnapshotEntry> currSorted, std::uint32_t surfaceW,
      std::uint32_t surfaceH, float contentScale, float textScale, std::uint64_t textMetricsGeneration
  );

  const std::vector<PaintSnapshotEntry>& prevSnapshot() const noexcept { return m_prevSnapshot; }
  std::vector<DamageVisualizerEntry>& visualizerEntries() noexcept { return m_visualizerEntries; }
  DamageRegion& prevVisualizerRegion() noexcept { return m_prevVisualizerRegion; }
  bool forceFullDamage() const noexcept { return m_forceFullDamage; }
  void setForceFullDamage(bool force) noexcept { m_forceFullDamage = force; }

private:
  std::vector<PaintSnapshotEntry> m_prevSnapshot;
  std::array<DamageRegion, kMaxBufferAge> m_history;
  std::size_t m_historyHead = 0;
  std::size_t m_historyCount = 0;
  std::uint32_t m_lastBufferWidth = 0;
  std::uint32_t m_lastBufferHeight = 0;
  float m_lastContentScale = 0.0F;
  float m_lastTextScale = 0.0F;
  std::uint64_t m_lastTextMetricsGeneration = 0;
  bool m_forceFullDamage = true;
  std::vector<DamageVisualizerEntry> m_visualizerEntries;
  DamageRegion m_prevVisualizerRegion;
};
