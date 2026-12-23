#include "ui/controls/input/caret_stops.h"

#include "ui/controls/input/edit_buffer.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

  constexpr float kLineYEpsilon = 0.5F;

  bool sameLineY(float a, float b) noexcept { return std::abs(a - b) < kLineYEpsilon; }

} // namespace

void CaretStops::reset() {
  m_byte.clear();
  m_x.clear();
  m_rect.clear();
  m_spans.clear();
  m_inLogicalOrder = true;
  m_wrapWidth = -1.0F;
  m_wrappedTextX = 0.0F;

  m_byte.push_back(0);
  for (std::size_t pos = 0; pos < m_buffer.text().size();) {
    pos = m_buffer.nextChar(pos);
    m_byte.push_back(pos);
  }
}

void CaretStops::layOutLine(Renderer& renderer, const TextFont& font) {
  reset();
  if (m_buffer.text().empty()) {
    m_x.push_back(0.0F);
    return;
  }
  renderer.measureTextCursorStops(m_buffer.text(), font, m_byte, m_x);
  if (m_x.size() != m_byte.size()) {
    m_x.assign(m_byte.size(), 0.0F);
  }
  m_inLogicalOrder = std::ranges::is_sorted(m_x);
  if (!m_inLogicalOrder) {
    renderer.measureTextCharSpans(m_buffer.text(), font, m_byte, m_spans);
  }
}

void CaretStops::layOutMasked(float cellWidth) {
  reset();
  float x = 0.0F;
  for (std::size_t i = 0; i < m_byte.size(); ++i) {
    m_x.push_back(x);
    x += cellWidth;
  }
}

void CaretStops::layOutWrapped(Renderer& renderer, const TextFont& font, float width) {
  reset();
  m_wrapWidth = width;
  if (m_buffer.text().empty()) {
    m_x.push_back(0.0F);
    m_rect.push_back(TextCursorStop{0.0F, 0.0F, renderer.fontRowExtent(font)});
    return;
  }
  renderer.measureTextCursorStopsWrapped(m_buffer.text(), font, m_byte, width, m_rect);
  if (m_rect.size() != m_byte.size()) {
    m_rect.assign(m_byte.size(), TextCursorStop{0.0F, 0.0F, font.size});
  }
  for (const TextCursorStop& stop : m_rect) {
    m_x.push_back(stop.x);
  }
  // The stops are in layout coordinates, but the label draws from its leftmost line: when every line is
  // right-aligned (RTL paragraphs in an LTR UI) that line starts inside the viewport.
  m_wrappedTextX = renderer.measureText(m_buffer.text(), font, width).alignOffsetX;
}

bool CaretStops::rightToLeftLine() const noexcept {
  return !wrapped() && !m_inLogicalOrder && m_x.front() > m_x.back();
}

float CaretStops::extent() const { return m_x.empty() ? 0.0F : *std::ranges::max_element(m_x); }

float CaretStops::xAt(std::size_t byte) const {
  const auto it = std::ranges::lower_bound(m_byte, byte);
  if (it != m_byte.end() && *it == byte) {
    return m_x[static_cast<std::size_t>(it - m_byte.begin())];
  }
  return m_x.empty() ? 0.0F : m_x.back();
}

std::size_t CaretStops::byteAtX(float x) const {
  if (m_x.empty()) {
    return 0;
  }
  std::size_t best = 0;
  float bestDistance = std::abs(m_x.front() - x);
  for (std::size_t i = 1; i < m_x.size(); ++i) {
    const float distance = std::abs(m_x[i] - x);
    if (distance < bestDistance) {
      best = i;
      bestDistance = distance;
    }
  }
  return m_byte[best];
}

std::size_t CaretStops::adjacentOnScreen(std::size_t byte, bool left, bool wordStart) const {
  // A word move lands on the nearest word start on screen; the logical next or previous one can sit
  // on the other side of the caret when it lies on a bidi run boundary.
  std::vector<std::size_t> wordStarts;
  if (wordStart) {
    std::size_t pos = 0;
    wordStarts.push_back(pos);
    while (pos < m_buffer.text().size()) {
      pos = m_buffer.nextWordStart(pos);
      wordStarts.push_back(pos);
    }
  }
  const float fromX = xAt(byte);
  std::size_t best = byte;
  float bestX = fromX;
  bool found = false;
  for (std::size_t i = 0; i < m_x.size(); ++i) {
    if (wordStart && !std::ranges::binary_search(wordStarts, m_byte[i])) {
      continue;
    }
    const float x = m_x[i];
    const bool ahead = left ? x < fromX - 0.5F : x > fromX + 0.5F;
    const bool closer = left ? x > bestX : x < bestX;
    if (ahead && (!found || closer)) {
      best = m_byte[i];
      bestX = x;
      found = true;
    }
  }
  return best;
}

std::size_t CaretStops::visibleStart(float scrollOffset) const {
  std::size_t start = 0;
  for (std::size_t i = 0; i < m_byte.size() && m_x[i] <= scrollOffset + 0.5F; ++i) {
    start = m_byte[i];
  }
  return std::min(start, m_buffer.previousChar(m_buffer.text().size()));
}

std::size_t CaretStops::visibleEnd(std::size_t start, float width) const {
  const float endX = xAt(start) + width;
  for (std::size_t i = 1; i < m_byte.size(); ++i) {
    if (m_x[i] >= endX - 0.5F) {
      return m_byte[i];
    }
  }
  return m_buffer.text().size();
}

bool CaretStops::hasCharSpans() const noexcept { return !m_spans.empty() && m_spans.size() + 1 == m_byte.size(); }

std::vector<TextCharSpan> CaretStops::selectionPieces() const {
  std::vector<TextCharSpan> pieces;
  for (std::size_t i = 0; i < m_spans.size(); ++i) {
    if (m_byte[i] >= m_buffer.selectionStart() && m_byte[i] < m_buffer.selectionEnd()) {
      pieces.push_back(m_spans[i]);
    }
  }
  std::ranges::sort(pieces, {}, &TextCharSpan::left);
  std::vector<TextCharSpan> merged;
  for (const TextCharSpan& piece : pieces) {
    if (!merged.empty() && piece.left <= merged.back().right + 0.5F) {
      merged.back().right = std::max(merged.back().right, piece.right);
    } else {
      merged.push_back(piece);
    }
  }
  return merged;
}

std::size_t CaretStops::indexAt(std::size_t byte) const {
  const auto it = std::ranges::lower_bound(m_byte, byte);
  if (it == m_byte.end()) {
    return m_byte.size() - 1;
  }
  return static_cast<std::size_t>(it - m_byte.begin());
}

float CaretStops::wrappedHeight() const noexcept {
  return m_rect.empty() ? 0.0F : m_rect.back().y + m_rect.back().height;
}

const TextCursorStop& CaretStops::rectAt(std::size_t byte) const { return m_rect[indexAt(byte)]; }

std::size_t CaretStops::byteAtPoint(float x, float y) const {
  if (!wrapped()) {
    return 0;
  }

  // Find the visual line containing y (clamped to first/last line).
  std::size_t lineFirst = 0;
  std::size_t lineLast = 0;
  for (std::size_t i = 0; i < m_rect.size();) {
    std::size_t j = i;
    while (j + 1 < m_rect.size() && sameLineY(m_rect[j + 1].y, m_rect[i].y)) {
      ++j;
    }
    lineFirst = i;
    lineLast = j;
    const float bottom = m_rect[i].y + m_rect[i].height;
    if (y < bottom || j + 1 >= m_rect.size()) {
      break;
    }
    i = j + 1;
  }

  // Nearest caret boundary by x within the line.
  std::size_t best = lineFirst;
  float bestDist = std::numeric_limits<float>::max();
  for (std::size_t i = lineFirst; i <= lineLast; ++i) {
    const float dist = std::abs(m_rect[i].x - x);
    if (dist < bestDist) {
      bestDist = dist;
      best = i;
    }
  }

  // Clicking past the end of a soft-wrapped line targets the wrap boundary
  // (one past the line's last char start) rather than before the last char.
  if (best == lineLast && lineLast + 1 < m_rect.size() && x > m_rect[lineLast].x) {
    const std::size_t byte = m_byte[lineLast];
    if (byte < m_buffer.text().size() && m_buffer.text()[byte] != '\n') {
      return m_byte[lineLast + 1];
    }
  }
  return m_byte[best];
}

std::size_t CaretStops::lineStart(std::size_t byte) const {
  if (!wrapped()) {
    return 0;
  }
  std::size_t idx = indexAt(byte);
  while (idx > 0 && sameLineY(m_rect[idx - 1].y, m_rect[idx].y)) {
    --idx;
  }
  return m_byte[idx];
}

std::size_t CaretStops::lineEnd(std::size_t byte) const {
  if (!wrapped()) {
    return m_buffer.text().size();
  }
  std::size_t idx = indexAt(byte);
  while (idx + 1 < m_rect.size() && sameLineY(m_rect[idx + 1].y, m_rect[idx].y)) {
    ++idx;
  }
  const std::size_t last = m_byte[idx];
  if (last >= m_buffer.text().size() || m_buffer.text()[last] == '\n') {
    // End-of-text stop, or the caret slot just before the newline: already the
    // visual end of this line.
    return last;
  }
  // Soft-wrapped line: the end position is the wrap boundary one char further
  // (the caret renders at the next line's start, no cursor affinity).
  return idx + 1 < m_byte.size() ? m_byte[idx + 1] : last;
}

std::size_t CaretStops::verticalMove(std::size_t from, int lineDelta, float x) const {
  if (!wrapped()) {
    return from;
  }

  // Distinct line tops, in stop order, plus the index of the current line.
  const std::size_t fromIdx = indexAt(from);
  std::vector<float> lineYs;
  std::size_t currentLine = 0;
  for (std::size_t i = 0; i < m_rect.size(); ++i) {
    if (lineYs.empty() || !sameLineY(lineYs.back(), m_rect[i].y)) {
      lineYs.push_back(m_rect[i].y);
    }
    if (i == fromIdx) {
      currentLine = lineYs.size() - 1;
    }
  }

  const std::ptrdiff_t target = static_cast<std::ptrdiff_t>(currentLine) + lineDelta;
  if (target < 0) {
    return 0;
  }
  if (target >= static_cast<std::ptrdiff_t>(lineYs.size())) {
    return m_buffer.text().size();
  }

  const float targetY = lineYs[static_cast<std::size_t>(target)];
  std::size_t best = fromIdx;
  float bestDist = std::numeric_limits<float>::max();
  for (std::size_t i = 0; i < m_rect.size(); ++i) {
    if (!sameLineY(m_rect[i].y, targetY)) {
      continue;
    }
    const float dist = std::abs(m_rect[i].x - x);
    if (dist < bestDist) {
      bestDist = dist;
      best = i;
    }
  }
  return m_byte[best];
}

std::vector<LayoutRect> CaretStops::selectionLines(float lineBreakStub) const {
  std::vector<LayoutRect> lines;
  if (!m_buffer.hasSelection() || !wrapped()) {
    return lines;
  }
  const std::size_t last = indexAt(m_buffer.selectionEnd());
  for (std::size_t i = indexAt(m_buffer.selectionStart()); i < last; ++i) {
    const TextCursorStop& a = m_rect[i];
    const TextCursorStop& b = m_rect[i + 1];
    // A char whose next boundary sits on another line ends its line; highlight
    // it with a short stub (its true advance is not in the stop data).
    const float boundaryX = sameLineY(a.y, b.y) ? b.x : a.x + lineBreakStub;
    const float spanStart = std::min(a.x, boundaryX);
    const float spanEnd = std::max(a.x, boundaryX);
    if (!lines.empty() && sameLineY(lines.back().y, a.y)) {
      LayoutRect& line = lines.back();
      const float right = std::max(line.x + line.width, spanEnd);
      line.x = std::min(line.x, spanStart);
      line.width = right - line.x;
      line.height = std::max(line.height, a.height);
    } else {
      lines.push_back(LayoutRect{.x = spanStart, .y = a.y, .width = spanEnd - spanStart, .height = a.height});
    }
  }
  return lines;
}
