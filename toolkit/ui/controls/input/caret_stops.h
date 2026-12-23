#pragma once

#include "render/core/renderer.h"
#include "render/scene/node.h"

#include <cstddef>
#include <vector>

class EditBuffer;

// Where the caret can stand in the laid out text: one stop per character boundary, in text
// coordinates (unscrolled, unaligned). Text on one line has x positions only; wrapped text also has a
// caret rect per stop. Maps between byte offsets, points and lines.
class CaretStops {
public:
  explicit CaretStops(const EditBuffer& buffer) : m_buffer(buffer) {}

  void layOutLine(Renderer& renderer, const TextFont& font);
  // Every character takes one equally wide cell.
  void layOutMasked(float cellWidth);
  void layOutWrapped(Renderer& renderer, const TextFont& font, float width);

  [[nodiscard]] bool empty() const noexcept { return m_byte.empty(); }
  [[nodiscard]] std::size_t characterCount() const noexcept { return m_byte.empty() ? 0 : m_byte.size() - 1; }
  // False when bidi reordering puts some stops of a line out of byte order (any right-to-left run).
  // Wrapped and masked text keep it true.
  [[nodiscard]] bool inLogicalOrder() const noexcept { return m_inLogicalOrder; }
  // A line whose paragraph direction, which Pango resolves from the text itself, is right-to-left: the
  // logical start is on its right edge and the logical end on its left.
  [[nodiscard]] bool rightToLeftLine() const noexcept;
  [[nodiscard]] float extent() const;
  [[nodiscard]] float xAt(std::size_t byte) const;
  [[nodiscard]] std::size_t byteAtX(float x) const;
  // The nearest stop on screen in that direction, or the nearest word start.
  [[nodiscard]] std::size_t adjacentOnScreen(std::size_t byte, bool left, bool wordStart) const;
  // The part of the line to draw for a scroll offset and a width.
  [[nodiscard]] std::size_t visibleStart(float scrollOffset) const;
  [[nodiscard]] std::size_t visibleEnd(std::size_t start, float width) const;
  // Per-character screen extents exist only for a line out of logical order, where a selection can
  // cover several separate pieces on screen.
  [[nodiscard]] bool hasCharSpans() const noexcept;
  [[nodiscard]] std::vector<TextCharSpan> selectionPieces() const;

  // Wrapped text. The functions below treat other text as a single line.
  [[nodiscard]] bool wrapped() const noexcept { return !m_rect.empty() && m_rect.size() == m_byte.size(); }
  [[nodiscard]] float wrapWidth() const noexcept { return m_wrapWidth; }
  // x of the drawn text block, so its lines land on the stops.
  [[nodiscard]] float wrappedTextX() const noexcept { return m_wrappedTextX; }
  [[nodiscard]] float wrappedHeight() const noexcept;
  // Only for wrapped text.
  [[nodiscard]] const TextCursorStop& rectAt(std::size_t byte) const;
  [[nodiscard]] std::size_t byteAtPoint(float x, float y) const;
  [[nodiscard]] std::size_t lineStart(std::size_t byte) const;
  [[nodiscard]] std::size_t lineEnd(std::size_t byte) const;
  // The position nearest to the column `x`, that many lines away.
  [[nodiscard]] std::size_t verticalMove(std::size_t from, int lineDelta, float x) const;
  // One rect per selected line; a selected line break shows as a stub of that width.
  [[nodiscard]] std::vector<LayoutRect> selectionLines(float lineBreakStub) const;

private:
  void reset();
  [[nodiscard]] std::size_t indexAt(std::size_t byte) const;

  const EditBuffer& m_buffer;
  std::vector<std::size_t> m_byte;
  // Parallel to m_byte.
  std::vector<float> m_x;
  std::vector<TextCursorStop> m_rect;
  // Parallel to m_byte minus the last stop.
  std::vector<TextCharSpan> m_spans;
  bool m_inLogicalOrder = true;
  float m_wrapWidth = -1.0F;
  float m_wrappedTextX = 0.0F;
};
