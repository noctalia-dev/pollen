#include "render/core/damage_region.h"

#include <algorithm>
#include <limits>
#include <utility>

BufferRect BufferRect::intersect(const BufferRect& other) const noexcept {
  if (empty() || other.empty()) {
    return {};
  }
  const std::int32_t x0 = std::max(x, other.x);
  const std::int32_t y0 = std::max(y, other.y);
  const std::int32_t x1 = std::min(right(), other.right());
  const std::int32_t y1 = std::min(bottom(), other.bottom());
  if (x1 <= x0 || y1 <= y0) {
    return {};
  }
  return BufferRect{.x = x0, .y = y0, .width = x1 - x0, .height = y1 - y0};
}

BufferRect BufferRect::unite(const BufferRect& other) const noexcept {
  if (empty()) {
    return other;
  }
  if (other.empty()) {
    return *this;
  }
  const std::int32_t x0 = std::min(x, other.x);
  const std::int32_t y0 = std::min(y, other.y);
  const std::int32_t x1 = std::max(right(), other.right());
  const std::int32_t y1 = std::max(bottom(), other.bottom());
  return BufferRect{.x = x0, .y = y0, .width = x1 - x0, .height = y1 - y0};
}

RenderScissor BufferRect::toGlScissor(std::uint32_t bufferHeight) const noexcept {
  if (empty()) {
    return {};
  }
  const auto bh = static_cast<std::int32_t>(bufferHeight);
  const std::int32_t glY = std::clamp(bh - bottom(), std::int32_t{0}, bh);
  return RenderScissor{.x = x, .y = glY, .width = width, .height = height};
}

namespace {

  BufferRect clampToSurface(BufferRect rect, std::uint32_t surfaceW, std::uint32_t surfaceH) noexcept {
    if (rect.empty() || surfaceW == 0 || surfaceH == 0) {
      return {};
    }
    const auto sw = static_cast<std::int32_t>(surfaceW);
    const auto sh = static_cast<std::int32_t>(surfaceH);
    const std::int32_t x0 = std::clamp(rect.x, std::int32_t{0}, sw);
    const std::int32_t y0 = std::clamp(rect.y, std::int32_t{0}, sh);
    const std::int32_t x1 = std::clamp(rect.right(), std::int32_t{0}, sw);
    const std::int32_t y1 = std::clamp(rect.bottom(), std::int32_t{0}, sh);
    if (x1 <= x0 || y1 <= y0) {
      return {};
    }
    return BufferRect{.x = x0, .y = y0, .width = x1 - x0, .height = y1 - y0};
  }

  void mergeOverlapping(std::vector<BufferRect>& rects) {
    bool merged = true;
    while (merged) {
      merged = false;
      for (std::size_t i = 0; i < rects.size() && !merged; ++i) {
        for (std::size_t j = i + 1; j < rects.size(); ++j) {
          if (rects[i].touchesOrIntersects(rects[j])) {
            rects[i] = rects[i].unite(rects[j]);
            rects.erase(rects.begin() + static_cast<std::ptrdiff_t>(j));
            merged = true;
            break;
          }
        }
      }
    }
  }

} // namespace

void DamageRegion::add(BufferRect rect, std::uint32_t surfaceW, std::uint32_t surfaceH) {
  rect = clampToSurface(rect, surfaceW, surfaceH);
  if (rect.empty()) {
    return;
  }

  m_rects.push_back(rect);
  mergeOverlapping(m_rects);

  while (m_rects.size() > kMaxRects) {
    std::size_t bestI = 0;
    std::size_t bestJ = 1;
    std::int64_t bestWaste = std::numeric_limits<std::int64_t>::max();
    for (std::size_t i = 0; i < m_rects.size(); ++i) {
      for (std::size_t j = i + 1; j < m_rects.size(); ++j) {
        const BufferRect combined = m_rects[i].unite(m_rects[j]);
        const std::int64_t waste = combined.area() - m_rects[i].area() - m_rects[j].area();
        if (waste < bestWaste) {
          bestWaste = waste;
          bestI = i;
          bestJ = j;
        }
      }
    }
    m_rects[bestI] = m_rects[bestI].unite(m_rects[bestJ]);
    m_rects.erase(m_rects.begin() + static_cast<std::ptrdiff_t>(bestJ));
    mergeOverlapping(m_rects);
  }
}

void DamageRegion::unite(const DamageRegion& other, std::uint32_t surfaceW, std::uint32_t surfaceH) {
  for (const BufferRect& rect : other.m_rects) {
    add(rect, surfaceW, surfaceH);
  }
}

void DamageRegion::setFull(std::uint32_t surfaceW, std::uint32_t surfaceH) {
  m_rects.clear();
  if (surfaceW > 0 && surfaceH > 0) {
    m_rects.push_back(
        BufferRect{
            .x = 0,
            .y = 0,
            .width = static_cast<std::int32_t>(surfaceW),
            .height = static_cast<std::int32_t>(surfaceH),
        }
    );
  }
}

bool DamageRegion::isFull(std::uint32_t surfaceW, std::uint32_t surfaceH) const noexcept {
  return m_rects.size() == 1
      && m_rects.front().x == 0
      && m_rects.front().y == 0
      && m_rects.front().width == static_cast<std::int32_t>(surfaceW)
      && m_rects.front().height == static_cast<std::int32_t>(surfaceH);
}

void DamageRegion::promoteToFullIfDense(std::uint32_t surfaceW, std::uint32_t surfaceH) {
  if (m_rects.empty() || surfaceW == 0 || surfaceH == 0 || isFull(surfaceW, surfaceH)) {
    return;
  }
  std::int64_t totalArea = 0;
  for (const BufferRect& rect : m_rects) {
    totalArea += rect.area();
  }
  const auto surfaceArea = static_cast<double>(surfaceW) * static_cast<double>(surfaceH);
  if (static_cast<double>(totalArea) >= static_cast<double>(kFullDamageAreaRatio) * surfaceArea) {
    setFull(surfaceW, surfaceH);
  }
}

void DamageRegion::appendGlScissors(std::uint32_t bufferHeight, std::vector<RenderScissor>& out) const {
  out.reserve(out.size() + m_rects.size());
  for (const BufferRect& rect : m_rects) {
    if (!rect.empty()) {
      out.push_back(rect.toGlScissor(bufferHeight));
    }
  }
}

bool PaintSnapshotEntry::matchesVisualState(const PaintSnapshotEntry& other) const noexcept {
  if (paintVersion != other.paintVersion
      || bufferBounds != other.bufferBounds
      || hasClip != other.hasClip
      || clipRect != other.clipRect
      || nodeWidth != other.nodeWidth
      || nodeHeight != other.nodeHeight
      || effectiveOpacity != other.effectiveOpacity) {
    return false;
  }

  for (std::size_t i = 0; i < 9; ++i) {
    if (worldTransform.m[i] != other.worldTransform.m[i]) {
      return false;
    }
  }
  return true;
}

DamageRegion diffPaintSnapshots(
    const std::vector<PaintSnapshotEntry>& prevSorted, const std::vector<PaintSnapshotEntry>& currSorted,
    std::uint32_t surfaceW, std::uint32_t surfaceH
) {
  DamageRegion damage;
  std::size_t i = 0;
  std::size_t j = 0;
  while (i < prevSorted.size() && j < currSorted.size()) {
    const auto& prev = prevSorted[i];
    const auto& curr = currSorted[j];
    if (prev.instanceKey < curr.instanceKey) {
      damage.add(prev.bufferBounds, surfaceW, surfaceH);
      ++i;
    } else if (curr.instanceKey < prev.instanceKey) {
      damage.add(curr.bufferBounds, surfaceW, surfaceH);
      ++j;
    } else {
      if (!prev.matchesVisualState(curr)) {
        damage.add(prev.bufferBounds, surfaceW, surfaceH);
        damage.add(curr.bufferBounds, surfaceW, surfaceH);
      }
      ++i;
      ++j;
    }
  }
  while (i < prevSorted.size()) {
    damage.add(prevSorted[i].bufferBounds, surfaceW, surfaceH);
    ++i;
  }
  while (j < currSorted.size()) {
    damage.add(currSorted[j].bufferBounds, surfaceW, surfaceH);
    ++j;
  }
  return damage;
}

void TargetDamageState::invalidateAll() noexcept {
  m_prevSnapshot.clear();
  for (auto& slot : m_history) {
    slot.clear();
  }
  m_historyHead = 0;
  m_historyCount = 0;
  m_forceFullDamage = true;
  m_visualizerEntries.clear();
  m_prevVisualizerRegion.clear();
}

bool TargetDamageState::needsFullDamage(
    std::uint32_t surfaceW, std::uint32_t surfaceH, float contentScale, float textScale,
    std::uint64_t textMetricsGeneration
) const noexcept {
  return m_forceFullDamage
      || surfaceW != m_lastBufferWidth
      || surfaceH != m_lastBufferHeight
      || contentScale != m_lastContentScale
      || textScale != m_lastTextScale
      || textMetricsGeneration != m_lastTextMetricsGeneration;
}

DamageRegion TargetDamageState::computePaintDamage(
    const DamageRegion& surfaceDamage, std::int32_t bufferAge, std::uint32_t surfaceW, std::uint32_t surfaceH
) const {
  DamageRegion paintDamage;
  if (m_forceFullDamage
      || bufferAge <= 0
      || static_cast<std::size_t>(bufferAge - 1) > m_historyCount
      || surfaceDamage.isFull(surfaceW, surfaceH)) {
    paintDamage.setFull(surfaceW, surfaceH);
    return paintDamage;
  }

  paintDamage.unite(surfaceDamage, surfaceW, surfaceH);
  const auto ageHistory = static_cast<std::size_t>(bufferAge - 1);
  for (std::size_t step = 1; step <= ageHistory; ++step) {
    const std::size_t idx = (m_historyHead + kMaxBufferAge - step) % kMaxBufferAge;
    paintDamage.unite(m_history[idx], surfaceW, surfaceH);
  }
  paintDamage.promoteToFullIfDense(surfaceW, surfaceH);
  return paintDamage;
}

void TargetDamageState::recordPresentedFrame(
    const DamageRegion& surfaceDamage, std::vector<PaintSnapshotEntry> currSorted, std::uint32_t surfaceW,
    std::uint32_t surfaceH, float contentScale, float textScale, std::uint64_t textMetricsGeneration
) {
  m_history[m_historyHead] = surfaceDamage;
  m_historyHead = (m_historyHead + 1) % kMaxBufferAge;
  m_historyCount = std::min(m_historyCount + 1, kMaxBufferAge);
  m_prevSnapshot = std::move(currSorted);
  m_lastBufferWidth = surfaceW;
  m_lastBufferHeight = surfaceH;
  m_lastContentScale = contentScale;
  m_lastTextScale = textScale;
  m_lastTextMetricsGeneration = textMetricsGeneration;
  m_forceFullDamage = false;
}
