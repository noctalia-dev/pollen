#pragma once

#include "core/timer_manager.h"
#include "render/core/color.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "ui/controls/input/caret_stops.h"
#include "ui/controls/input/password_mask.h"
#include "ui/palette.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class EditBuffer;
class InputArea;
class Label;
class RectNode;

// Shows an EditBuffer: the text (or its mask or the placeholder), the selection and the blinking caret,
// clipped to this node and scrolled so the caret stays visible. A single line scrolls sideways; multiline
// text wraps at the width and scrolls vertically. The owner sizes the node before anything that depends
// on the visible area, and tells it when the buffer changed.
class InputTextView final : public Node {
public:
  // `area` tells whether the field has the focus or is being dragged in.
  InputTextView(const EditBuffer& buffer, const InputArea& area);

  void setFont(TextFont font);
  [[nodiscard]] const TextFont& font() const noexcept;
  void setPlaceholder(std::string_view placeholder);
  [[nodiscard]] bool showsPlaceholder() const noexcept;
  void setTextAlign(TextAlign align);
  void setMasked(bool masked);
  [[nodiscard]] bool masked() const noexcept { return m_masked; }
  void setMultiline(bool multiline);
  [[nodiscard]] bool multiline() const noexcept { return m_multiline; }

  struct Colors {
    ColorSpec text;
    Color caret;
    Color selection;
  };
  void setColors(const Colors& colors);

  // The buffer's text changed; the next layout scrolls the caret into view.
  void textChanged();
  // The caret or the selection moved: scrolls the caret into view and places both.
  void caretMoved();
  // Places the caret and the selection without scrolling multiline text.
  void updateGeometry();
  // Shows the caret and lets it blink again after a short rest.
  void showCaret();
  void focusGained();
  void focusLost();

  // Pans along the direction the text scrolls in, without moving the caret. False when it was at the end.
  bool scrollBy(float delta);
  void resetScroll();

  // The stops of the current text, laid out again first if it changed since the last layout.
  const CaretStops& stops();
  // The position nearest to a point in this view.
  [[nodiscard]] std::size_t byteAt(float x, float y);
  // The caret in this view's coordinates.
  [[nodiscard]] LayoutRect caretRect() const noexcept;
  [[nodiscard]] float lineHeight() const noexcept;
  [[nodiscard]] int linesPerPage() const noexcept;

  void measureText(Renderer& renderer);

private:
  void doLayout(Renderer& renderer) override;
  void doRebindRenderer(Renderer& renderer) override { m_renderer = &renderer; }

  void invalidateStops();
  void updateLabelText();
  void updateLabelSlice(Renderer& renderer);
  void placeLabel();
  void placeSingleLine();
  void placeMultiline();
  void updateLeadSlack(Renderer& renderer);
  void scrollToCaretX();
  void scrollToCaretY();
  void clampScroll();
  void resizeSelectionRects(std::size_t count);
  void updateCaretVisibility();
  void startBlink();
  [[nodiscard]] bool showsMask() const noexcept;
  [[nodiscard]] bool slicesLabel() const noexcept;
  [[nodiscard]] float restingScrollX() const;
  [[nodiscard]] float visibleTextHeight() const noexcept;

  const EditBuffer& m_buffer;
  const InputArea& m_area;
  RectNode* m_selectionRect = nullptr;
  Label* m_label = nullptr;
  RectNode* m_caret = nullptr;
  // One per line or bidi piece when a single rect can't cover the selection.
  std::vector<RectNode*> m_selectionRects;
  PasswordMask m_mask{*this};

  std::string m_placeholder;
  TextAlign m_textAlign = TextAlign::Start;
  bool m_masked = false;
  bool m_multiline = false;

  // Retained from doLayout() (same surface-stable lifetime contract as Image::m_renderer) so pointer
  // hit-testing and navigation can refresh the stops immediately after preedit removal.
  Renderer* m_renderer = nullptr;
  CaretStops m_stops;
  bool m_stopsDirty = true;
  std::uint64_t m_metricsGeneration = 0;

  float m_labelY = 0.0F;
  // The label of a long single line holds only the part around the visible area.
  std::string m_labelSlice;
  std::size_t m_labelSliceStart = 0;
  float m_labelSliceX = 0.0F;

  // Free space before a line that is aligned away from the left edge.
  float m_leadSlack = 0.0F;
  float m_scrollX = 0.0F;
  float m_scrollY = 0.0F;
  // Multiline: the caret moved or the text changed since the last layout, so
  // the next layout scrolls it into view. Otherwise layout keeps the offset.
  bool m_scrollToCaretPending = false;

  bool m_caretLit = true;
  Timer m_blinkTimer;
};
