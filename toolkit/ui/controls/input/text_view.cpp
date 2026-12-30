#include "ui/controls/input/text_view.h"

#include "render/core/render_styles.h"
#include "render/scene/input_area.h"
#include "render/scene/rect_node.h"
#include "ui/controls/input/edit_buffer.h"
#include "ui/controls/label.h"
#include "ui/style.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <utility>

namespace {

  constexpr float kCaretWidth = 1.25F;
  constexpr float kCaretPadV = 4.0F;
  constexpr float kCaretMinHeight = 14.0F;
  constexpr float kCaretHeightRatio = 0.50F;
  constexpr float kCaretEndPadding = 2.0F;
  constexpr float kCaretRevealPadding = 3.0F;
  constexpr auto kBlinkInterval = std::chrono::milliseconds(530);
  constexpr auto kBlinkResumeDelay = std::chrono::milliseconds(650);
  // Keep in sync with cairo_text_renderer single-texture width clip (GL_MAX_TEXTURE_SIZE).
  constexpr float kMaxLabelRasterWidth = 8192.0F - 64.0F;
  // Multiline mode: vertical text inset and the stub highlight width (in em) marking a selected line break.
  constexpr float kMultilinePadV = Style::spaceSm;
  constexpr float kSelectionLineBreakStubEm = 0.4F;

} // namespace

InputTextView::InputTextView(const EditBuffer& buffer, const InputArea& area)
    : m_buffer(buffer), m_area(area), m_stops(buffer) {
  setClipChildren(true);
  setHitTestVisible(false);

  // 0: selection highlight (rendered behind text)
  auto selection = std::make_unique<RectNode>();
  selection->setStyle(
      RoundedRectStyle{
          .fill = colorForRole(ColorRole::Primary),
          .fillMode = FillMode::Solid,
      }
  );
  selection->setVisible(false);
  m_selectionRect = static_cast<RectNode*>(addChild(std::move(selection)));

  // 1: text
  auto label = std::make_unique<Label>();
  label->setMaxLines(1);
  label->setColor(colorSpecFromRole(ColorRole::OnSurface));
  m_label = static_cast<Label*>(addChild(std::move(label)));

  // 2: caret
  auto caret = std::make_unique<RectNode>();
  caret->setStyle(
      RoundedRectStyle{
          .fill = colorForRole(ColorRole::Primary),
          .fillMode = FillMode::Solid,
      }
  );
  caret->setVisible(false);
  m_caret = static_cast<RectNode*>(addChild(std::move(caret)));
}

void InputTextView::setFont(TextFont font) {
  font.size = std::max(1.0F, font.size);
  if (m_label->font() == font) {
    return;
  }
  m_label->setFont(std::move(font));
  invalidateStops();
}

const TextFont& InputTextView::font() const noexcept { return m_label->font(); }

void InputTextView::setPlaceholder(std::string_view placeholder) {
  if (m_placeholder == placeholder) {
    return;
  }
  m_placeholder = std::string(placeholder);
  if (m_buffer.text().empty()) {
    updateLabelText();
    markLayoutDirty();
  }
}

bool InputTextView::showsPlaceholder() const noexcept { return m_buffer.text().empty() && !m_placeholder.empty(); }

void InputTextView::setTextAlign(TextAlign align) {
  if (m_textAlign == align) {
    return;
  }
  m_textAlign = align;
  markLayoutDirty();
}

void InputTextView::setMasked(bool masked) {
  if (m_masked == masked) {
    return;
  }
  m_masked = masked;
  if (!masked) {
    m_mask.clear();
  }
  textChanged();
}

void InputTextView::setMultiline(bool multiline) {
  if (m_multiline == multiline) {
    return;
  }
  m_multiline = multiline;
  m_label->setMaxLines(multiline ? 0 : 1);
  if (!multiline) {
    m_label->setMaxWidth(0.0F);
    resizeSelectionRects(0);
    m_selectionRect->setVisible(false);
  }
  resetScroll();
  textChanged();
}

void InputTextView::setColors(const Colors& colors) {
  auto selectionStyle = m_selectionRect->style();
  selectionStyle.radius = Style::scaledRadius(2.0F);
  selectionStyle.fill = colors.selection;
  m_selectionRect->setStyle(selectionStyle);
  for (RectNode* rect : m_selectionRects) {
    rect->setStyle(selectionStyle);
  }

  auto caretStyle = m_caret->style();
  caretStyle.radius = Style::scaledRadius(1.0F);
  caretStyle.fill = colors.caret;
  m_caret->setStyle(caretStyle);

  m_label->setColor(colors.text);
  m_mask.setColor(resolveColorSpec(colors.text));
}

void InputTextView::textChanged() {
  updateLabelText();
  invalidateStops();
}

void InputTextView::invalidateStops() {
  m_stopsDirty = true;
  m_scrollToCaretPending = true;
  markLayoutDirty();
}

void InputTextView::updateLabelText() {
  m_labelSlice.clear();
  if (showsPlaceholder()) {
    m_label->setText(m_placeholder);
  } else if (m_masked) {
    m_label->setText(std::string{});
  } else {
    m_label->setText(m_buffer.text());
  }
}

bool InputTextView::showsMask() const noexcept { return m_masked && !m_buffer.text().empty(); }

void InputTextView::measureText(Renderer& renderer) {
  // The font or text scale can change while the edit buffer stays put (input_bidi).
  const auto generation = renderer.textMetricsGeneration();
  if (!m_stopsDirty && generation == m_metricsGeneration) {
    return;
  }
  if (generation != m_metricsGeneration) {
    m_metricsGeneration = generation;
    m_scrollToCaretPending = true;
  }
  if (m_multiline) {
    m_stops.layOutWrapped(renderer, font(), width());
  } else if (m_masked) {
    m_stops.layOutMasked(PasswordMask::cellWidth(font().size));
  } else {
    m_stops.layOutLine(renderer, font());
  }
  m_stopsDirty = false;
}

const CaretStops& InputTextView::stops() {
  if (m_stopsDirty && m_renderer != nullptr) {
    measureText(*m_renderer);
    updateLeadSlack(*m_renderer);
    clampScroll();
  }
  return m_stops;
}

void InputTextView::updateLeadSlack(Renderer& renderer) {
  m_leadSlack = 0.0F;
  if (m_multiline || (m_textAlign == TextAlign::Start && !Style::rtl() && !m_stops.rightToLeftLine())) {
    return;
  }

  const bool empty = m_buffer.text().empty();
  float textExtent = 0.0F;
  if (!empty) {
    textExtent = m_stops.extent();
  } else if (!m_placeholder.empty()) {
    textExtent = renderer.measureText(m_placeholder, font()).width;
  }
  // An empty field without placeholder has zero extent but still places its caret by alignment.
  if (width() > 0.0F && (textExtent > 0.0F || empty) && textExtent + 0.5F < width()) {
    m_leadSlack = m_textAlign == TextAlign::Center ? std::round((width() - textExtent) * 0.5F)
                                                   : std::max(0.0F, width() - textExtent - kCaretWidth);
  }
}

bool InputTextView::slicesLabel() const noexcept {
  // A slice is laid out on its own, which only lines up with the full-text stops when every stop
  // advances left to right with the byte offset.
  return !Style::rtl() && m_stops.inLogicalOrder();
}

void InputTextView::updateLabelSlice(Renderer& renderer) {
  const bool sliced = slicesLabel();
  std::size_t start = 0;
  std::size_t end = m_buffer.text().size();
  if (sliced) {
    const float pad = std::max(width(), font().size * 4.0F);
    start = m_stops.visibleStart(m_scrollX);
    end = m_stops.visibleEnd(start, std::min(kMaxLabelRasterWidth, width() + pad * 2.0F));
  }
  if (end <= start) {
    return;
  }

  std::string slice = m_buffer.text().substr(start, end - start);
  m_labelSliceX = sliced ? m_stops.xAt(start) : 0.0F;
  m_labelSliceStart = start;
  if (slice != m_labelSlice) {
    m_labelSlice = std::move(slice);
    m_label->setText(m_labelSlice);
  }
  // The font or the height can change without the text.
  m_label->measure(renderer);
  m_labelY = std::round((height() - m_label->height()) * 0.5F);
}

void InputTextView::placeLabel() {
  if (showsMask()) {
    return;
  }
  if (m_multiline) {
    m_label->setPosition(m_stops.wrappedTextX(), m_labelY - m_scrollY);
    return;
  }
  const float sliceX = m_buffer.text().empty() ? 0.0F : m_labelSliceX;
  m_label->setPosition(sliceX - m_scrollX + m_leadSlack, m_labelY);
}

void InputTextView::doLayout(Renderer& renderer) {
  m_renderer = &renderer;
  m_label->setVisible(!showsMask());

  // Wrapped stops depend on the width, not just the text.
  if (m_multiline && m_stops.wrapWidth() != width()) {
    m_stopsDirty = true;
    m_scrollToCaretPending = true;
  }
  measureText(renderer);
  updateLeadSlack(renderer);

  if (m_multiline) {
    // Only follow the caret when it moved or the text reflowed; any other
    // relayout keeps the user's wheel position.
    if (m_area.focused() && m_scrollToCaretPending) {
      scrollToCaretY();
    } else {
      clampScroll();
    }
    m_scrollToCaretPending = false;
  } else if (m_area.focused()) {
    scrollToCaretX();
  } else {
    m_scrollX = restingScrollX();
  }

  if (m_multiline) {
    m_label->setMaxWidth(width());
    m_label->measure(renderer);
    m_labelY = kMultilinePadV;
  } else if (showsPlaceholder()) {
    m_label->measure(renderer);
    m_labelY = std::round((height() - m_label->height()) * 0.5F);
  } else if (!m_buffer.text().empty() && !m_masked) {
    updateLabelSlice(renderer);
  }

  if (showsMask()) {
    m_mask.layout(renderer, m_stops.characterCount(), font().size, m_leadSlack - m_scrollX, height());
  } else {
    m_mask.clear();
    placeLabel();
  }

  updateGeometry();
  updateCaretVisibility();
}

void InputTextView::caretMoved() {
  if (m_multiline) {
    scrollToCaretY();
  }
  updateGeometry();
  updateCaretVisibility();
  markPaintDirty();
}

void InputTextView::updateGeometry() {
  if (m_multiline) {
    placeMultiline();
  } else {
    placeSingleLine();
  }
}

void InputTextView::placeMultiline() {
  // Vertical scroll is maintained by the callers (scrollToCaretY / wheel /
  // drag); this only places the nodes for the current offset.
  placeLabel();

  TextCursorStop stop{0.0F, 0.0F, lineHeight()};
  if (m_stops.wrapped()) {
    stop = m_stops.rectAt(m_buffer.caret());
  }
  m_caret->setPosition(stop.x, stop.y + kMultilinePadV - m_scrollY);
  m_caret->setFrameSize(kCaretWidth, std::max(1.0F, stop.height));

  m_selectionRect->setVisible(false);
  const std::vector<LayoutRect> lines = m_stops.selectionLines(font().size * kSelectionLineBreakStubEm);
  resizeSelectionRects(lines.size());
  for (std::size_t i = 0; i < lines.size(); ++i) {
    RectNode* rect = m_selectionRects[i];
    rect->setPosition(lines[i].x, lines[i].y + kMultilinePadV - m_scrollY);
    rect->setFrameSize(std::max(1.0F, lines[i].width), std::max(1.0F, lines[i].height));
    rect->setVisible(true);
  }
}

void InputTextView::placeSingleLine() {
  const float previousScrollX = m_scrollX;
  if (m_area.focused() || m_area.pressed() || m_buffer.hasSelection()) {
    scrollToCaretX();
  } else {
    m_scrollX = restingScrollX();
  }
  if (std::abs(m_scrollX - previousScrollX) > 0.001F) {
    if (slicesLabel() && !m_buffer.text().empty() && m_stops.visibleStart(m_scrollX) != m_labelSliceStart) {
      markLayoutDirty();
    } else {
      placeLabel();
      markPaintDirty();
    }
  }

  const float maxCaretHeight = std::max(0.0F, height() - kCaretPadV * 2.0F);
  const float caretHeight =
      std::clamp(height() * kCaretHeightRatio, std::min(kCaretMinHeight, maxCaretHeight), maxCaretHeight);
  const float caretY = std::round((height() - caretHeight) * 0.5F);
  const float textX = m_leadSlack - m_scrollX;
  m_caret->setPosition(textX + m_stops.xAt(m_buffer.caret()), caretY);
  m_caret->setFrameSize(kCaretWidth, caretHeight);

  if (m_buffer.hasSelection() && m_stops.hasCharSpans()) {
    const std::vector<TextCharSpan> pieces = m_stops.selectionPieces();
    m_selectionRect->setVisible(false);
    resizeSelectionRects(pieces.size());
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      RectNode* rect = m_selectionRects[i];
      rect->setPosition(textX + pieces[i].left, caretY);
      rect->setFrameSize(std::max(1.0F, pieces[i].right - pieces[i].left), caretHeight);
      rect->setVisible(true);
    }
    return;
  }

  resizeSelectionRects(0);
  m_selectionRect->setVisible(m_buffer.hasSelection());
  if (m_buffer.hasSelection()) {
    const float startX = textX + m_stops.xAt(m_buffer.selectionStart());
    const float endX = textX + m_stops.xAt(m_buffer.selectionEnd());
    m_selectionRect->setPosition(std::min(startX, endX), caretY);
    m_selectionRect->setFrameSize(std::abs(endX - startX), caretHeight);
  }
}

void InputTextView::resizeSelectionRects(std::size_t count) {
  while (m_selectionRects.size() > count) {
    removeChild(m_selectionRects.back());
    m_selectionRects.pop_back();
  }
  while (m_selectionRects.size() < count) {
    auto rect = std::make_unique<RectNode>();
    rect->setStyle(m_selectionRect->style());
    rect->setVisible(false);
    m_selectionRects.push_back(static_cast<RectNode*>(insertChildAt(0, std::move(rect))));
  }
}

void InputTextView::scrollToCaretX() {
  if (width() <= 0.0F) {
    m_scrollX = 0.0F;
    return;
  }

  const float caretX = m_stops.xAt(m_buffer.caret()) + m_leadSlack;
  const float rightEdge = width() - kCaretRevealPadding - kCaretWidth;
  if (caretX - m_scrollX < kCaretRevealPadding) {
    m_scrollX = caretX - kCaretRevealPadding;
  } else if (caretX - m_scrollX > rightEdge) {
    m_scrollX = caretX - rightEdge;
  }
  clampScroll();
}

void InputTextView::scrollToCaretY() {
  const float visible = visibleTextHeight();
  if (!m_stops.wrapped() || visible <= 0.0F) {
    m_scrollY = 0.0F;
    return;
  }
  const TextCursorStop& stop = m_stops.rectAt(m_buffer.caret());
  if (stop.y < m_scrollY) {
    m_scrollY = stop.y;
  } else if (stop.y + stop.height > m_scrollY + visible) {
    m_scrollY = stop.y + stop.height - visible;
  }
  clampScroll();
}

void InputTextView::clampScroll() {
  if (m_multiline) {
    m_scrollY = std::clamp(m_scrollY, 0.0F, std::max(0.0F, m_stops.wrappedHeight() - visibleTextHeight()));
    return;
  }
  if (m_buffer.text().empty()) {
    m_scrollX = 0.0F;
    return;
  }
  const float maxOffset = std::max(0.0F, m_stops.extent() - width() + kCaretWidth + kCaretEndPadding);
  m_scrollX = std::clamp(m_scrollX, 0.0F, maxOffset);
}

float InputTextView::restingScrollX() const {
  // An unfocused field shows the logical start of its value, which is the right end of RTL text.
  return m_stops.rightToLeftLine() ? std::max(0.0F, m_stops.extent() - width()) : 0.0F;
}

bool InputTextView::scrollBy(float delta) {
  float& offset = m_multiline ? m_scrollY : m_scrollX;
  const float previous = offset;
  offset += delta;
  clampScroll();
  return std::abs(offset - previous) >= 0.001F;
}

void InputTextView::resetScroll() { m_scrollX = m_scrollY = 0.0F; }

std::size_t InputTextView::byteAt(float x, float y) {
  const CaretStops& current = stops();
  return m_multiline ? current.byteAtPoint(x, y - kMultilinePadV + m_scrollY)
                     : current.byteAtX(x + m_scrollX - m_leadSlack);
}

LayoutRect InputTextView::caretRect() const noexcept {
  return {.x = m_caret->x(), .y = m_caret->y(), .width = m_caret->width(), .height = m_caret->height()};
}

float InputTextView::visibleTextHeight() const noexcept { return std::max(0.0F, height() - kMultilinePadV * 2.0F); }

float InputTextView::lineHeight() const noexcept {
  if (m_stops.wrapped()) {
    return std::max(1.0F, m_stops.rectAt(m_buffer.caret()).height);
  }
  return std::max(1.0F, font().size * 1.4F);
}

int InputTextView::linesPerPage() const noexcept {
  return std::max(1, static_cast<int>(std::floor(visibleTextHeight() / lineHeight())));
}

void InputTextView::focusGained() {
  startBlink();
  m_caretLit = true;
  updateCaretVisibility();
  m_scrollToCaretPending = true;
  markLayoutDirty();
}

void InputTextView::focusLost() {
  m_blinkTimer.stop();
  m_caretLit = false;
  updateCaretVisibility();
  if (!m_multiline) {
    resetScroll();
  }
  markLayoutDirty();
}

void InputTextView::updateCaretVisibility() { m_caret->setVisible(m_area.focused() && m_caretLit); }

void InputTextView::showCaret() {
  m_caretLit = true;
  updateCaretVisibility();
  markPaintDirty();
  if (m_area.focused()) {
    m_blinkTimer.start(kBlinkResumeDelay, [this] { startBlink(); });
  } else {
    m_blinkTimer.stop();
  }
}

void InputTextView::startBlink() {
  m_blinkTimer.startRepeating(kBlinkInterval, [this] {
    m_caretLit = !m_caretLit;
    updateCaretVisibility();
    markPaintDirty();
  });
}
