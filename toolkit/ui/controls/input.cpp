#include "ui/controls/input.h"

#include "core/deferred_call.h"
#include "core/input/key_chord.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "core/text_clipboard.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/animation/animation.h"
#include "render/animation/animation_manager.h"
#include "render/core/color.h"
#include "render/core/render_styles.h"
#include "render/core/renderer.h"
#include "render/scene/glyph_node.h"
#include "render/scene/input_area.h"
#include "render/scene/rect_node.h"
#include "render/text/glyph_registry.h"
#include "ui/controls/label.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/string_utils.h"
#include "wayland/text_input_service.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <wayland-client-protocol.h>

namespace {

  TextClipboard* g_clipboard = nullptr;
  Input::PasswordMaskStyle g_passwordMaskStyle = Input::PasswordMaskStyle::CircleFilled;
  bool g_readlineShortcuts = false;
  std::function<bool(std::uint32_t, std::uint32_t)> g_validateKeyMatcher;

  constexpr float kMinWidth = 48.0F;
  constexpr float kCursorWidth = 1.25F;
  constexpr float kCursorPadV = 4.0F;
  constexpr float kCursorMinHeight = 14.0F;
  constexpr float kCursorHeightRatio = 0.50F;
  constexpr float kCursorRevealPadding = 2.0F;
  constexpr float kClearGlyphScale = 0.85F;
  constexpr auto kCursorBlinkInterval = std::chrono::milliseconds(530);
  constexpr auto kCursorBlinkResumeDelay = std::chrono::milliseconds(650);
  constexpr float kTextInnerInset = 3.0F;
  constexpr float kPlaceholderAlpha = 0.68F;
  constexpr float kPrimaryPlaceholderAlpha = 0.50F;
  constexpr float kPasswordGlyphScale = 0.82F;
  constexpr auto kDoubleClickThreshold = std::chrono::milliseconds(400);
  constexpr float kDoubleClickDistance = 6.0F;
  // Keep in sync with cairo_text_renderer single-texture width clip (GL_MAX_TEXTURE_SIZE).
  constexpr float kMaxLabelRasterWidth = 8192.0F - 64.0F;
  // Multiline mode: vertical text inset, wheel step in lines, and the stub
  // highlight width (in em) marking a selected line break.
  constexpr float kMultilinePadV = Style::spaceSm;
  constexpr float kWheelScrollLines = 3.0F;
  constexpr float kSelectionLineBreakStubEm = 0.4F;

  float chromeScaleForControlHeight(float controlHeight) noexcept {
    return std::max(0.1F, controlHeight / Style::controlHeight);
  }

  char32_t passwordMaskCodepointForIndex(std::size_t index) {
    if (g_passwordMaskStyle == Input::PasswordMaskStyle::CircleFilled) {
      return GlyphRegistry::lookup("circle-filled");
    }
    static const std::array<char32_t, 7> randomCodepoints = {
        GlyphRegistry::lookup("circle-filled"),        GlyphRegistry::lookup("pentagon-filled"),
        GlyphRegistry::lookup("michelin-star-filled"), GlyphRegistry::lookup("square-rounded-filled"),
        GlyphRegistry::lookup("guitar-pick-filled"),   GlyphRegistry::lookup("blob-filled"),
        GlyphRegistry::lookup("triangle-filled"),
    };
    return randomCodepoints[index % randomCodepoints.size()];
  }

  void layoutPasswordMaskGlyph(
      Renderer& renderer, GlyphNode& glyph, char32_t codepoint, float glyphSize, float cellX, float cellSize,
      float inputHeight
  ) {
    glyph.setCodepoint(codepoint);
    glyph.setFontSize(glyphSize);
    glyph.setHitTestVisible(false);
    const auto metrics = renderer.measureGlyph(codepoint, glyphSize);
    // Shared horizontal em grid; per-glyph ink center on a common row line.
    const float cellCenterX = cellX + cellSize * 0.5F;
    const float emCenterX = glyphSize * 0.5F;
    const float inkCenterY = (metrics.top + metrics.bottom) * 0.5F;
    const float rowCenterY = inputHeight * 0.5F;
    glyph.setPosition(cellCenterX - emCenterX, rowCenterY - inkCenterY);
    // The node origin is the glyph baseline, so the ink center is the pivot animated scale/rotation must use.
    glyph.setTransformOrigin((metrics.left + metrics.right) * 0.5F, inkCenterY);
  }

  Color resolved(ColorRole role, float alpha = 1.0F) { return colorForRole(role, alpha); }

  std::int32_t byteOffsetToProtocolInt(std::size_t value) {
    return static_cast<std::int32_t>(
        std::min<std::size_t>(value, static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()))
    );
  }

} // namespace

Input::Input() {
  // 0: background
  auto bg = std::make_unique<RectNode>();
  m_background = static_cast<RectNode*>(addChild(std::move(bg)));

  // 1: text viewport clip layer
  auto textViewport = std::make_unique<Node>();
  textViewport->setClipChildren(true);
  textViewport->setHitTestVisible(false);
  m_textViewport = addChild(std::move(textViewport));

  // Text-layer children:
  // 0: selection highlight (rendered behind text)
  auto sel = std::make_unique<RectNode>();
  sel->setStyle(
      RoundedRectStyle{
          .fill = resolved(ColorRole::Primary),
          .fillMode = FillMode::Solid,
          .radius = 2.0F,
      }
  );
  sel->setOpacity(0.3F);
  sel->setVisible(false);
  m_selectionRect = static_cast<RectNode*>(m_textViewport->addChild(std::move(sel)));

  // 1: text
  auto label = std::make_unique<Label>();
  label->setMaxLines(1);
  label->setColor(colorSpecFromRole(ColorRole::OnSurface));
  m_label = static_cast<Label*>(m_textViewport->addChild(std::move(label)));

  // 2: cursor
  auto cursor = std::make_unique<RectNode>();
  cursor->setStyle(
      RoundedRectStyle{
          .fill = resolved(ColorRole::Primary),
          .fillMode = FillMode::Solid,
          .radius = 1.0F,
      }
  );
  cursor->setVisible(false);
  m_cursor = static_cast<RectNode*>(m_textViewport->addChild(std::move(cursor)));

  // Full-field input area.
  auto area = std::make_unique<InputArea>();
  area->setFocusable(true);
  area->setTextInputClient(this);
  area->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT);
  area->setOnEnter([this](const InputArea::PointerData& /*data*/) { applyVisualState(); });
  area->setOnLeave([this] { applyVisualState(); });
  area->setOnFocusGain([this] {
    revealCursor();
    startCursorBlink();
    applyVisualState();
    m_revealCursorYPending = true;
    markLayoutDirty();
    // Focus gain is delivered before pointer press in the same dispatch pass.
    // Defer scroll-to-caret so click placement sees the blurred scroll offset (0).
    const std::weak_ptr<int> alive = m_aliveToken;
    DeferredCall::callLater([this, alive] {
      if (alive.expired() || m_inputArea == nullptr || !m_inputArea->focused()) {
        return;
      }
      requestCaretUpdate();
    });
    if (m_onFocusGain) {
      m_onFocusGain();
    }
  });
  area->setOnFocusLoss([this] {
    const std::weak_ptr<int> alive = m_aliveToken;
    ++m_editRevision;
    const bool removedPreedit = m_buffer.removePreedit();
    stopCursorBlink();
    updateCursorVisibility();
    if (!m_multiline) {
      m_scrollOffset = 0.0F;
    }
    applyVisualState();
    markLayoutDirty();
    if (removedPreedit) {
      updateDisplayText();
      markTextContentChanged();
    }
    const auto onSubmit = m_submitOnFocusLoss ? m_onSubmit : nullptr;
    const auto onFocusLoss = m_onFocusLoss;
    const std::string value = m_buffer.text();
    if (!notifyCompositionChanged()) {
      return;
    }
    if (onSubmit) {
      onSubmit(value);
      if (alive.expired()) {
        return;
      }
    }
    if (onFocusLoss) {
      onFocusLoss();
    }
  });
  area->setOnPress([this](const InputArea::PointerData& data) {
    if (data.pressed) {
      if (!cancelPreedit()) {
        return;
      }
      m_goalCaretX.reset();
      ensureCursorStopsFresh();
      const float textStartX = m_horizontalPadding + kTextInnerInset;
      std::size_t offset = m_multiline
          ? m_stops.byteAtPoint(data.localX - textStartX, data.localY - kMultilinePadV + m_scrollOffsetY)
          : m_stops.byteAtX(data.localX - textStartX + m_scrollOffset - m_contentLeadSlack);
      const auto now = std::chrono::steady_clock::now();
      const bool inMultiClickWindow = data.button == BTN_LEFT
          && m_hasLastPrimaryPress
          && now - m_lastPrimaryPressTime <= kDoubleClickThreshold
          && std::abs(data.localX - m_lastPrimaryPressX) <= kDoubleClickDistance
          && std::abs(data.localY - m_lastPrimaryPressY) <= kDoubleClickDistance;

      if (data.button == BTN_LEFT) {
        m_primaryClickCount = inMultiClickWindow ? (m_primaryClickCount >= 3 ? 1 : m_primaryClickCount + 1) : 1;
        m_lastPrimaryPressTime = now;
        m_lastPrimaryPressX = data.localX;
        m_lastPrimaryPressY = data.localY;
        m_hasLastPrimaryPress = true;
      } else {
        m_hasLastPrimaryPress = false;
        m_primaryClickCount = 0;
      }

      if (data.button == BTN_LEFT && m_primaryClickCount == 2) {
        m_pointerSelectGranularity = PointerSelectGranularity::Word;
        m_buffer.select(m_buffer.wordStart(offset), m_buffer.wordEnd(offset));
        m_pointerSelectPivotStart = m_buffer.selectionStart();
        m_pointerSelectPivotEnd = m_buffer.selectionEnd();
      } else if (data.button == BTN_LEFT && m_primaryClickCount == 3) {
        m_pointerSelectGranularity = PointerSelectGranularity::Line;
        selectLineAtByteOffset(offset);
        m_pointerSelectPivotStart = m_buffer.selectionStart();
        m_pointerSelectPivotEnd = m_buffer.selectionEnd();
      } else {
        m_pointerSelectGranularity = PointerSelectGranularity::Character;
        m_pointerSelectPivotStart = offset;
        m_pointerSelectPivotEnd = offset;
        m_buffer.moveCaret(offset, false);
      }
      requestCaretUpdate();
      revealCursor();
      notifyTextInputStateChanged(TextInputChangeCause::Other);
    }
  });
  area->setOnMotion([this](const InputArea::PointerData& data) {
    if (m_inputArea != nullptr && m_inputArea->pressed()) {
      m_goalCaretX.reset();
      ensureCursorStopsFresh();
      const float textStartX = m_horizontalPadding + kTextInnerInset;
      if (m_multiline) {
        // Drag near the top/bottom edge pans the viewport a line per motion event.
        const float heightPx = height() > 0.0F ? height() : m_controlHeight;
        const float edgePx = 12.0F;
        if (data.localY <= edgePx) {
          m_scrollOffsetY -= currentLineHeight();
        } else if (data.localY >= heightPx - edgePx) {
          m_scrollOffsetY += currentLineHeight();
        }
        clampScrollOffsetY();
        const std::size_t offset =
            m_stops.byteAtPoint(data.localX - textStartX, data.localY - kMultilinePadV + m_scrollOffsetY);
        extendPointerSelectionToByteOffset(offset);
        updateInteractiveGeometry();
        updateCursorVisibility();
        markPaintDirty();
        revealCursor();
        notifyTextInputStateChanged(TextInputChangeCause::Other);
        return;
      }
      const float widthPx = width() > 0.0F ? width() : kMinWidth;
      const float edgePx = std::max(12.0F, m_horizontalPadding);
      const float scrollNudge = std::max(4.0F, textViewportWidth() * 0.02F);
      bool handledByEdgeScroll = false;
      std::size_t offset = m_buffer.caret();
      if (data.localX <= edgePx) {
        m_scrollOffset -= scrollNudge;
        offset = m_buffer.previousChar(m_buffer.caret());
        handledByEdgeScroll = true;
      } else if (data.localX >= widthPx - edgePx) {
        m_scrollOffset += scrollNudge;
        offset = m_buffer.nextChar(m_buffer.caret());
        handledByEdgeScroll = true;
      }
      clampScrollOffset();
      if (!handledByEdgeScroll) {
        offset = m_stops.byteAtX(data.localX - textStartX + m_scrollOffset - m_contentLeadSlack);
      }
      extendPointerSelectionToByteOffset(offset);
      requestCaretUpdate();
      revealCursor();
      notifyTextInputStateChanged(TextInputChangeCause::Other);
    }
  });
  area->setOnAxisHandler([this](const InputArea::PointerData& data) {
    if (data.axis != WL_POINTER_AXIS_VERTICAL_SCROLL || m_inputArea == nullptr || !m_inputArea->focused()) {
      return false;
    }
    if (m_multiline) {
      // Pan the viewport without moving the caret.
      const float delta = data.scrollDelta(currentLineHeight() * kWheelScrollLines);
      if (delta == 0.0F) {
        return false;
      }
      const float previous = m_scrollOffsetY;
      m_scrollOffsetY += delta;
      clampScrollOffsetY();
      if (std::abs(m_scrollOffsetY - previous) < 0.001F) {
        return false;
      }
      updateInteractiveGeometry();
      markPaintDirty();
      return true;
    }
    const float delta = data.scrollSteps();
    if (delta == 0.0F) {
      return false;
    }
    // Wheel should move caret through text, not pan viewport directly.
    const std::size_t caret = m_buffer.caret();
    m_buffer.moveCaret(delta > 0.0F ? m_buffer.previousChar(caret) : m_buffer.nextChar(caret), false);
    requestCaretUpdate();
    revealCursor();
    notifyTextInputStateChanged(TextInputChangeCause::Other);
    return true;
  });
  area->setOnKeyDown([this](const InputArea::KeyData& k) { handleKey(k.sym, k.utf32, k.modifiers, k.preedit); });
  m_inputArea = static_cast<InputArea*>(addChild(std::move(area)));

  // Optional clear button, kept above the full-field input area for hit-testing.
  auto clearButtonArea = std::make_unique<InputArea>();
  clearButtonArea->setOnEnter([this](const InputArea::PointerData& /*data*/) { applyVisualState(); });
  clearButtonArea->setOnLeave([this] { applyVisualState(); });
  clearButtonArea->setOnClick([this](const InputArea::PointerData& data) {
    if (data.button == BTN_LEFT) {
      clearFromButton();
    }
  });
  clearButtonArea->setVisible(false);
  m_clearButtonArea = static_cast<InputArea*>(addChild(std::move(clearButtonArea)));

  auto clearGlyph = std::make_unique<GlyphNode>();
  clearGlyph->setCodepoint(GlyphRegistry::lookup("close"));
  clearGlyph->setHitTestVisible(false);
  m_clearButtonGlyph = static_cast<GlyphNode*>(m_clearButtonArea->addChild(std::move(clearGlyph)));

  applyVisualState();
  m_paletteConn = paletteChanged().connect([this] {
    updateDisplayText();
    applyVisualState();
  });
  m_inputBordersConn = Style::inputBordersChanged().connect([this] { applyVisualState(); });
  m_radiusConn = Style::cornerRadiusChanged().connect([this] { applyVisualState(); });
}

Input::~Input() {
  m_aliveToken.reset();
  if (m_textInputService != nullptr) {
    m_textInputService->clearFocusedClient(this);
  }
}

void Input::setValue(std::string_view value) {
  m_buffer.setText(value);
  m_goalCaretX.reset();
  updateDisplayText();
  notifyTextInputStateChanged(TextInputChangeCause::Other);
  markTextContentChanged();
  notifyCompositionChanged();
}

void Input::setPlaceholder(std::string_view placeholder) {
  if (m_placeholder == placeholder) {
    return;
  }
  m_placeholder = std::string(placeholder);
  if (m_buffer.text().empty()) {
    updateDisplayText();
    markLayoutDirty();
  }
}

void Input::setFont(TextFont font) {
  font.size = std::max(1.0F, font.size);
  if (m_label->font() == font) {
    return;
  }
  m_label->setFont(std::move(font));
  markTextContentChanged();
}

void Input::setFontSize(float size) { setFont(m_label->font().sized(size)); }

void Input::setControlHeight(float height) {
  const float next = std::max(1.0F, height);
  if (m_controlHeight == next) {
    return;
  }
  m_controlHeight = next;
  markLayoutDirty();
}

void Input::setHorizontalPadding(float padding) {
  m_horizontalPadding = std::max(0.0F, padding);
  markLayoutDirty();
}

void Input::setClearButtonWidth(float width) {
  m_clearButtonWidth = std::max(0.0F, width);
  markLayoutDirty();
}

void Input::setClearButtonEnabled(bool enabled) {
  if (m_clearButtonEnabled == enabled) {
    return;
  }
  m_clearButtonEnabled = enabled;
  markLayoutDirty();
}

void Input::setPasswordMode(bool enabled) {
  // Mutually exclusive with multiline; multiline wins.
  if (enabled && m_multiline) {
    return;
  }
  if (m_buffer.secret() == enabled) {
    return;
  }
  m_buffer.setSecret(enabled);
  m_passwordRevealed = false;
  if (!enabled) {
    syncPasswordGlyphNodes(0);
  }
  updateDisplayText();
  notifyTextInputStateChanged(TextInputChangeCause::Other);
  markTextContentChanged();
}

void Input::setPasswordRevealed(bool revealed) {
  if (!m_buffer.secret() || m_passwordRevealed == revealed) {
    return;
  }
  m_passwordRevealed = revealed;
  if (m_passwordRevealed) {
    syncPasswordGlyphNodes(0);
  }
  updateDisplayText();
  notifyTextInputStateChanged(TextInputChangeCause::Other);
  markTextContentChanged();
}

void Input::setMultiline(bool enabled) {
  if (m_multiline == enabled) {
    return;
  }
  m_multiline = enabled;
  if (enabled && m_buffer.secret()) {
    m_buffer.setSecret(false);
    m_passwordRevealed = false;
    syncPasswordGlyphNodes(0);
  }
  if (m_label != nullptr) {
    m_label->setMaxLines(enabled ? 0 : 1);
    if (!enabled) {
      m_label->setMaxWidth(0.0F);
    }
  }
  if (!enabled) {
    syncSelectionLineRects(0);
    if (m_selectionRect != nullptr) {
      m_selectionRect->setVisible(false);
    }
  }
  m_scrollOffset = 0.0F;
  m_scrollOffsetY = 0.0F;
  m_goalCaretX.reset();
  updateDisplayText();
  notifyTextInputStateChanged(TextInputChangeCause::Other);
  markTextContentChanged();
}

void Input::setInvalid(bool invalid) {
  if (m_invalid == invalid) {
    return;
  }
  m_invalid = invalid;
  applyVisualState();
  markPaintDirty();
}

void Input::setFrameVisible(bool visible) {
  if (m_frameVisible == visible) {
    return;
  }
  m_frameVisible = visible;
  applyVisualState();
  markPaintDirty();
}

void Input::setEmbeddedOnSolidPrimary(bool embedded) {
  if (m_embeddedOnSolidPrimary == embedded) {
    return;
  }
  m_embeddedOnSolidPrimary = embedded;
  applyVisualState();
  markPaintDirty();
}

void Input::setMinLayoutWidth(float width) {
  const float next = std::max(0.0F, width);
  if (m_minLayoutWidth == next) {
    return;
  }
  m_minLayoutWidth = next;
  markLayoutDirty();
}

void Input::setTextAlign(TextAlign align) {
  if (m_textAlign == align) {
    return;
  }
  m_textAlign = align;
  markLayoutDirty();
}

void Input::setOnChange(std::function<void(const std::string&)> callback) { m_onChange = std::move(callback); }

void Input::setOnCompositionChange(std::function<void(bool)> callback) {
  m_reportedComposing = composing();
  m_onCompositionChange = std::move(callback);
}

void Input::setOnSubmit(std::function<void(const std::string&)> callback) { m_onSubmit = std::move(callback); }

void Input::setOnKeyEvent(std::function<bool(std::uint32_t, std::uint32_t)> callback) {
  m_onKeyEvent = std::move(callback);
}

void Input::setOnFocusLoss(std::function<void()> callback) { m_onFocusLoss = std::move(callback); }

void Input::setOnFocusGain(std::function<void()> callback) { m_onFocusGain = std::move(callback); }

void Input::setSubmitOnFocusLoss(bool enabled) { m_submitOnFocusLoss = enabled; }

void Input::setSubmitOnEnter(bool enabled) { m_submitOnEnter = enabled; }

void Input::setSurfaceOpacity(float opacity) {
  const float clamped = std::clamp(opacity, 0.0F, 1.0F);
  if (m_surfaceOpacity == clamped) {
    return;
  }
  m_surfaceOpacity = clamped;
  applyVisualState();
}

void Input::setSurfaceRole(ColorRole role) {
  if (m_surfaceRole == role) {
    return;
  }
  m_surfaceRole = role;
  applyVisualState();
}

void Input::setEnabled(bool enabled) {
  if (m_enabled == enabled) {
    return;
  }
  m_enabled = enabled;
  ++m_editRevision;
  if (m_inputArea != nullptr) {
    m_inputArea->setEnabled(enabled);
  }
  if (m_clearButtonArea != nullptr) {
    m_clearButtonArea->setEnabled(enabled);
  }
  setOpacity(enabled ? 1.0F : 0.55F);
  applyVisualState();
  if (!enabled) {
    textInputResetPreedit();
  }
}

void Input::setTextClipboard(TextClipboard* clipboard) noexcept { g_clipboard = clipboard; }

TextClipboard* Input::textClipboard() noexcept { return g_clipboard; }

void Input::setValidateKeyMatcher(std::function<bool(std::uint32_t, std::uint32_t)> matcher) noexcept {
  g_validateKeyMatcher = std::move(matcher);
}

void Input::setPasswordMaskStyle(PasswordMaskStyle style) noexcept { g_passwordMaskStyle = style; }

void Input::setReadlineShortcutsEnabled(bool enabled) noexcept { g_readlineShortcuts = enabled; }

void Input::selectAll() {
  if (cancelPreedit()) {
    selectRange(0, m_buffer.text().size());
  }
}

void Input::selectRange(std::size_t start, std::size_t end) {
  if (!cancelPreedit()) {
    return;
  }
  m_buffer.select(start, end);
  updateInteractiveGeometry();
  revealCursor();
  notifyTextInputStateChanged(TextInputChangeCause::Other);
  markPaintDirty();
}

bool Input::cancelPreedit() {
  if (!m_buffer.removePreedit()) {
    return true;
  }
  updateDisplayText();
  markTextContentChanged();
  return notifyCompositionChanged();
}

TextInputState Input::textInputState() const {
  EditBuffer::Surrounding surrounding = m_buffer.surrounding();

  float cursorSceneX = 0.0F;
  float cursorSceneY = 0.0F;
  if (m_textViewport != nullptr) {
    Node::absolutePosition(m_textViewport, cursorSceneX, cursorSceneY);
  }
  if (m_cursor != nullptr) {
    cursorSceneX += m_cursor->x();
    cursorSceneY += m_cursor->y();
  }

  const bool password = m_buffer.secret();
  const float cursorWidth = m_cursor != nullptr ? m_cursor->width() : 1.0F;
  const float cursorHeight = m_cursor != nullptr ? m_cursor->height() : m_controlHeight;
  return TextInputState{
      .surroundingText = password ? std::string{} : std::move(surrounding.text),
      .cursor = byteOffsetToProtocolInt(surrounding.caret),
      .anchor = byteOffsetToProtocolInt(surrounding.anchor),
      .cursorRectX = static_cast<std::int32_t>(std::round(cursorSceneX)),
      .cursorRectY = static_cast<std::int32_t>(std::round(cursorSceneY)),
      .cursorRectWidth = static_cast<std::int32_t>(std::max(1.0F, std::round(cursorWidth))),
      .cursorRectHeight = static_cast<std::int32_t>(std::max(1.0F, std::round(cursorHeight))),
      .purpose = password ? TextInputPurpose::Password : TextInputPurpose::Normal,
      .sendSurroundingText = !password,
      .sensitiveData = password,
      .hiddenText = passwordMasked(),
      .preeditVisible = !password,
  };
}

void Input::textInputApplyEdit(const TextInputEdit& edit) {
  if (!m_inputArea->enabled()) {
    return;
  }
  const std::weak_ptr<int> alive = m_aliveToken;
  ++m_editRevision;
  const EditBuffer::InputMethodResult result = m_buffer.applyInputMethodEdit(edit);
  if (result.textChanged || edit.submit) {
    updateDisplayText();
    markTextContentChanged();
    updateInteractiveGeometry();
    revealCursor();
    markPaintDirty();
  }

  const std::optional<std::string> submitValue =
      edit.submit ? std::optional<std::string>{m_buffer.text()} : std::nullopt;
  const auto onChange = m_onChange;
  const auto onSubmit = m_onSubmit;
  if (!notifyCompositionChanged()) {
    return;
  }
  if (result.committed.has_value() && onChange) {
    onChange(*result.committed);
    if (alive.expired()) {
      return;
    }
  }
  if (submitValue.has_value() && onSubmit) {
    onSubmit(*submitValue);
  }
}

void Input::textInputResetPreedit() {
  if (!m_buffer.removePreedit()) {
    return;
  }
  ++m_editRevision;
  updateDisplayText();
  markTextContentChanged();
  updateInteractiveGeometry();
  revealCursor();
  markPaintDirty();
  notifyCompositionChanged();
}

void Input::textInputActivated(TextInputService& service) { m_textInputService = &service; }

void Input::textInputDeactivated(TextInputService& service) {
  if (m_textInputService == &service) {
    ++m_editRevision;
    m_textInputService = nullptr;
  }
}

void Input::markTextContentChanged() {
  m_textMetricsDirty = true;
  m_revealCursorYPending = true;
  markLayoutDirty();
}

void Input::ensureCursorStopsFresh() {
  if (!m_textMetricsDirty || m_renderer == nullptr) {
    return;
  }
  rebuildCursorStops(*m_renderer);
  const float minFromHint = m_minLayoutWidth > 0.0F ? m_minLayoutWidth : 0.0F;
  const float wBase = width() > 0.0F ? width() : (minFromHint > 0.0F ? minFromHint : kMinWidth);
  const float w = std::max(wBase, minFromHint);
  recomputeContentLeadSlack(*m_renderer, w, clearButtonVisible());
  if (m_multiline) {
    clampScrollOffsetY();
  } else {
    clampScrollOffset();
  }
}

void Input::rebuildCursorStops(Renderer& renderer) {
  if (!m_textMetricsDirty) {
    return;
  }
  if (m_multiline) {
    m_stops.layOutWrapped(renderer, m_label->font(), textViewportWidth());
  } else if (passwordMasked()) {
    m_stops.layOutMasked(std::round(m_label->font().size * kPasswordGlyphScale));
  } else {
    m_stops.layOutLine(renderer, m_label->font());
  }
  m_textMetricsDirty = false;
}

void Input::recomputeContentLeadSlack(Renderer& renderer, float width, bool showClearButton) {
  m_contentLeadSlack = 0.0F;
  if (m_multiline || (m_textAlign != TextAlign::Center && !Style::rtl() && !m_stops.rightToLeftLine())) {
    return;
  }

  const float textInset = m_horizontalPadding + kTextInnerInset;
  const float rightInset = showClearButton ? clearButtonTextReserveWidth() : textInset;
  const float viewportWidth = std::max(0.0F, width - textInset - rightInset);
  float textExtent = 0.0F;
  const bool showPasswordGlyphs = passwordMasked() && !m_buffer.text().empty();
  if (showPasswordGlyphs) {
    const std::size_t charCount = m_stops.characterCount();
    const float passwordCellSize = std::round(m_label->font().size * kPasswordGlyphScale);
    textExtent = static_cast<float>(charCount) * passwordCellSize;
  } else if (!m_buffer.text().empty() && !m_stops.empty()) {
    textExtent = m_stops.extent();
  } else if (m_buffer.text().empty() && !m_placeholder.empty()) {
    textExtent = renderer.measureText(m_placeholder, m_label->font()).width;
  }
  // An empty field without placeholder has zero extent but still places its caret by alignment.
  if (viewportWidth > 0.0F && (textExtent > 0.0F || m_buffer.text().empty()) && textExtent + 0.5F < viewportWidth) {
    m_contentLeadSlack = m_textAlign == TextAlign::Center ? std::round((viewportWidth - textExtent) * 0.5F)
                                                          : std::max(0.0F, viewportWidth - textExtent - kCursorWidth);
  }
}

void Input::updateLabelVisibleSlice(Renderer& renderer) {
  if (m_label == nullptr || m_buffer.text().empty() || passwordMasked()) {
    return;
  }

  const bool sliced = labelSlicingEnabled();
  std::size_t sliceStart = 0;
  std::size_t sliceEnd = m_buffer.text().size();
  if (sliced) {
    const float viewportW = textViewportWidth();
    const float pad = std::max(viewportW, m_label->font().size * 4.0F);
    const float sliceContentW = std::min(kMaxLabelRasterWidth, viewportW + pad * 2.0F);
    sliceStart = m_stops.visibleStart(m_scrollOffset);
    sliceEnd = m_stops.visibleEnd(sliceStart, sliceContentW);
  }
  if (sliceEnd <= sliceStart) {
    return;
  }

  const std::string slice = m_buffer.text().substr(sliceStart, sliceEnd - sliceStart);
  m_labelSliceOriginX = sliced ? m_stops.xAt(sliceStart) : 0.0F;
  m_labelVisibleStartByte = sliceStart;
  if (slice != m_labelVisibleSlice) {
    m_labelVisibleSlice = slice;
    m_label->setText(m_labelVisibleSlice);
    m_label->measure(renderer);
    const float h = m_controlHeight;
    m_cachedLabelY = std::round((h - m_label->height()) * 0.5F);
  }
}

void Input::syncLabelScrollPosition() {
  if (m_label == nullptr || (passwordMasked() && !m_buffer.text().empty())) {
    return;
  }
  if (m_multiline) {
    m_label->setPosition(m_stops.wrappedTextX(), m_cachedLabelY - m_scrollOffsetY);
    return;
  }
  if (m_buffer.text().empty()) {
    m_label->setPosition(-m_scrollOffset + m_contentLeadSlack, m_cachedLabelY);
    return;
  }
  m_label->setPosition(m_labelSliceOriginX - m_scrollOffset + m_contentLeadSlack, m_cachedLabelY);
}

void Input::doLayout(Renderer& renderer) {
  m_renderer = &renderer;
  const float minFromHint = m_minLayoutWidth > 0.0F ? m_minLayoutWidth : 0.0F;
  const float wBase = width() > 0.0F ? width() : (minFromHint > 0.0F ? minFromHint : kMinWidth);
  const float w = std::max(wBase, minFromHint);
  // Multiline keeps whatever height layout assigned (explicit or flex-grown)
  // instead of forcing the single-line control height.
  const float h = m_multiline && height() > 0.0F ? height() : m_controlHeight;
  setSize(w, h);
  const bool showClearButton = clearButtonVisible();

  const bool showPasswordGlyphs = passwordMasked() && !m_buffer.text().empty();
  m_label->setVisible(!showPasswordGlyphs);

  // Wrapped stops depend on the viewport width, not just the text.
  if (m_multiline && m_stops.wrapWidth() != textViewportWidth()) {
    m_textMetricsDirty = true;
    m_revealCursorYPending = true;
  }
  rebuildCursorStops(renderer);
  recomputeContentLeadSlack(renderer, w, showClearButton);

  const bool focused = m_inputArea != nullptr && m_inputArea->focused();
  if (m_multiline) {
    // Only follow the caret when it moved or the text reflowed; any other
    // relayout keeps the user's wheel position.
    if (focused && m_revealCursorYPending) {
      ensureCursorVisibleY();
    } else {
      clampScrollOffsetY();
    }
    m_revealCursorYPending = false;
  } else if (focused) {
    ensureCursorVisible();
  } else {
    m_scrollOffset = restingScrollOffset();
  }

  if (m_multiline) {
    m_label->setMaxWidth(textViewportWidth());
    m_label->measure(renderer);
    m_cachedLabelY = kMultilinePadV;
  } else if (!showPasswordGlyphs) {
    if (m_buffer.text().empty() && !m_placeholder.empty()) {
      m_label->measure(renderer);
      m_cachedLabelY = std::round((h - m_label->height()) * 0.5F);
    } else if (!m_buffer.text().empty()) {
      updateLabelVisibleSlice(renderer);
    }
  }

  std::size_t charCount = 0;
  if (showPasswordGlyphs) {
    charCount = m_stops.characterCount();
  }
  float passwordGlyphSize = 0.0F;
  const float passwordCellSize = showPasswordGlyphs ? std::round(m_label->font().size * kPasswordGlyphScale) : 0.0F;
  if (showPasswordGlyphs) {
    passwordGlyphSize = m_label->font().size * kPasswordGlyphScale;
  }

  if (showPasswordGlyphs) {
    syncPasswordGlyphNodes(charCount);
    float gx = m_contentLeadSlack - m_scrollOffset;
    for (std::size_t i = 0; i < m_passwordGlyphs.size(); ++i) {
      auto* glyph = m_passwordGlyphs[i];
      layoutPasswordMaskGlyph(
          renderer, *glyph, passwordMaskCodepointForIndex(i), passwordGlyphSize, gx, passwordCellSize, h
      );
      glyph->setVisible(true);
      gx += passwordCellSize;
    }
  } else {
    syncPasswordGlyphNodes(0);
    syncLabelScrollPosition();
  }

  m_background->setPosition(0.0F, 0.0F);
  m_background->setFrameSize(w, h);

  if (m_textViewport != nullptr) {
    const float textInset = m_horizontalPadding + kTextInnerInset;
    const float rightInset = showClearButton ? clearButtonTextReserveWidth() : textInset;
    const float viewportW = std::max(0.0F, w - textInset - rightInset);
    m_textViewport->setPosition(textInset, 0.0F);
    m_textViewport->setSize(viewportW, h);
  }

  m_inputArea->setPosition(0.0F, 0.0F);
  m_inputArea->setFrameSize(w, h);

  if (m_clearButtonArea != nullptr && m_clearButtonGlyph != nullptr) {
    const float buttonSize = clearButtonHitWidth();
    m_clearButtonArea->setVisible(showClearButton);
    m_clearButtonArea->setPosition(std::max(0.0F, w - buttonSize), 0.0F);
    m_clearButtonArea->setFrameSize(buttonSize, h);

    const float clearGlyphSize = std::round(m_label->font().size * kClearGlyphScale);
    const auto metrics = renderer.measureGlyph(m_clearButtonGlyph->codepoint(), clearGlyphSize);
    const float glyphCenterX = (metrics.left + metrics.right) * 0.5F;
    const float glyphInkCenter = (metrics.top + metrics.bottom) * 0.5F;
    m_clearButtonGlyph->setFontSize(clearGlyphSize);
    m_clearButtonGlyph->setPosition(buttonSize * 0.5F - glyphCenterX, h * 0.5F - glyphInkCenter);
  }

  updateInteractiveGeometry();
  applyVisualState();
  updateCursorVisibility();
}

void Input::handleKey(std::uint32_t sym, std::uint32_t utf32, std::uint32_t modifiers, bool preedit) {
  if (!m_inputArea->enabled()) {
    return;
  }
  if ((preedit && utf32 == 0) || (composing() && KeySymbol::isBackspace(sym))) {
    textInputResetPreedit();
    return;
  }
  // onSubmit/onKeyEvent below can synchronously destroy this Input (e.g. closing a
  // dialog that owns it). Bail before touching members if that happens.
  const std::weak_ptr<int> alive = m_aliveToken;

  const bool validateMatch = g_validateKeyMatcher && g_validateKeyMatcher(sym, modifiers);
  const bool shift = (modifiers & KeyMod::Shift) != 0;
  const bool ctrl = (modifiers & KeyMod::Ctrl) != 0;
  const bool plainPrintableText = isPlainPrintableKey(utf32, modifiers, preedit);

  // A printable key that doubles as a keybind chord (Space is bound to Validate)
  // is text while the field is focused, not an activation to hand to the panel.
  if (m_onKeyEvent && !(plainPrintableText && validateMatch)) {
    if (m_onKeyEvent(sym, modifiers)) {
      return;
    }
    if (alive.expired() || !m_inputArea->enabled()) {
      return;
    }
  }
  const bool undoShortcut = ctrl && !shift && (sym == 'z' || sym == 'Z');
  const bool redoShortcut = (ctrl && (sym == 'y' || sym == 'Y')) || (ctrl && shift && (sym == 'z' || sym == 'Z'));
  const bool clearShortcut = ctrl && !shift && (sym == 'u' || sym == 'U');

  const bool alt = (modifiers & KeyMod::Alt) != 0;
  const bool lineEditCaretToEnd = g_readlineShortcuts && ctrl && !shift && (sym == 'e' || sym == 'E');
  const bool lineEditCaretBack = g_readlineShortcuts && ctrl && !shift && (sym == 'b' || sym == 'B');
  const bool lineEditCaretForward = g_readlineShortcuts && ctrl && !shift && (sym == 'f' || sym == 'F');
  const bool lineEditWordBack = g_readlineShortcuts && alt && (sym == 'b' || sym == 'B');
  const bool lineEditWordForward = g_readlineShortcuts && alt && (sym == 'f' || sym == 'F');
  const bool lineEditDeleteWordBack = g_readlineShortcuts && ctrl && (sym == 'w' || sym == 'W');
  const bool lineEditDeleteToEnd = g_readlineShortcuts && ctrl && !shift && (sym == 'k' || sym == 'K');
  const bool lineEditDeleteWordForward = g_readlineShortcuts && alt && (sym == 'd' || sym == 'D');
  const bool lineEditShortcut = lineEditCaretToEnd
      || lineEditCaretBack
      || lineEditCaretForward
      || lineEditWordBack
      || lineEditWordForward
      || lineEditDeleteWordBack
      || lineEditDeleteToEnd
      || lineEditDeleteWordForward;

  const bool verticalNav = m_multiline
      && (KeySymbol::isUp(sym) || KeySymbol::isDown(sym) || KeySymbol::isPageUp(sym) || KeySymbol::isPageDown(sym));

  // Any non-vertical key breaks an Up/Down run's sticky column.
  if (!verticalNav) {
    m_goalCaretX.reset();
  }

  // Ignore non-text keys that aren't handled below. Ctrl chords may still have utf32 == 0.
  if (utf32 == 0 && !preedit && !ctrl) {
    const bool navigationOrEdit = KeySymbol::isBackspace(sym)
        || KeySymbol::isDelete(sym)
        || KeySymbol::isLeft(sym)
        || KeySymbol::isRight(sym)
        || KeySymbol::isHome(sym)
        || KeySymbol::isEnd(sym)
        || KeySymbol::isInsert(sym)
        || verticalNav
        || lineEditShortcut;
    if (!navigationOrEdit && !validateMatch) {
      return;
    }
  }

  // Remove previous preedit text (restoring any selection it replaced) before processing.
  const bool removedPreedit = m_buffer.removePreedit();
  if (removedPreedit) {
    markTextContentChanged();
  }

  const std::size_t caret = m_buffer.caret();
  const std::size_t textEnd = m_buffer.text().size();
  const bool selected = m_buffer.hasSelection();
  const auto eraseSelection = [this] { return m_buffer.erase(m_buffer.selectionStart(), m_buffer.selectionEnd()); };
  // The key that submits also ends a composition: the submitted value is the text without it.
  // False when the key has no more to do or a callback destroyed this Input.
  const auto submit = [this, alive, removedPreedit] {
    if (removedPreedit) {
      refreshEditedText();
      if (!notifyCompositionChanged()) {
        return false;
      }
    }
    if (m_onSubmit) {
      m_onSubmit(m_buffer.text());
      if (alive.expired()) {
        return false;
      }
    }
    return !removedPreedit;
  };
  bool changed = false;
  bool insertedPreedit = false;

  const bool copyShortcut = ctrl && (KeySymbol::isInsert(sym) || sym == 'c' || sym == 'C');
  const bool cutShortcut =
      (ctrl && (sym == 'x' || sym == 'X')) || (!ctrl && shift && KeySymbol::isDelete(sym) && selected);
  const bool pasteShortcut = (ctrl && (sym == 'v' || sym == 'V')) || (!ctrl && shift && KeySymbol::isInsert(sym));

  if (undoShortcut || redoShortcut) {
    const std::string previousValue = m_buffer.text();
    const bool restored = undoShortcut ? m_buffer.undo() : m_buffer.redo();
    if (restored) {
      updateDisplayText();
      updateInteractiveGeometry();
      applyVisualState();
    }
    if (restored || removedPreedit) {
      refreshEditedText();
      if (!notifyCompositionChanged()) {
        return;
      }
    }
    if (restored && m_buffer.text() != previousValue && m_onChange) {
      m_onChange(m_buffer.text());
    }
    return;
  }
  if (clearShortcut) {
    changed = m_buffer.erase(0, g_readlineShortcuts ? caret : textEnd);
  } else if (ctrl && (sym == 'a' || sym == 'A')) {
    m_buffer.select(0, g_readlineShortcuts ? 0 : textEnd);
  } else if (lineEditCaretToEnd) {
    m_buffer.moveCaret(textEnd, false);
  } else if (lineEditCaretBack) {
    m_buffer.moveCaret(selected ? m_buffer.selectionStart() : m_buffer.previousChar(caret), false);
  } else if (lineEditCaretForward) {
    m_buffer.moveCaret(selected ? m_buffer.selectionEnd() : m_buffer.nextChar(caret), false);
  } else if (lineEditWordBack) {
    m_buffer.moveCaret(m_buffer.previousWordStart(caret), false);
  } else if (lineEditWordForward) {
    m_buffer.moveCaret(m_buffer.nextWordEnd(caret), false);
  } else if (lineEditDeleteWordBack) {
    changed = selected ? eraseSelection() : m_buffer.erase(m_buffer.previousWordStart(caret), caret);
  } else if (lineEditDeleteToEnd) {
    changed = m_buffer.erase(caret, textEnd);
  } else if (lineEditDeleteWordForward) {
    changed = m_buffer.erase(caret, m_buffer.nextWordEnd(caret));
  } else if (copyShortcut) {
    if (g_clipboard != nullptr && selected && !m_buffer.secret()) {
      g_clipboard->setClipboardText(m_buffer.selectedText());
    }
  } else if (cutShortcut) {
    if (g_clipboard != nullptr && selected) {
      if (!m_buffer.secret()) {
        g_clipboard->setClipboardText(m_buffer.selectedText());
      }
      changed = eraseSelection();
    }
  } else if (pasteShortcut) {
    if (g_clipboard != nullptr) {
      if (removedPreedit) {
        refreshEditedText();
      }
      if (!notifyCompositionChanged()) {
        return;
      }
      const auto revision = ++m_editRevision;
      g_clipboard->requestClipboardText([this, alive, revision](std::optional<std::string> text) {
        if (alive.expired()
            || revision != m_editRevision
            || !m_inputArea->enabled()
            || !m_inputArea->focused()
            || composing()
            || !text.has_value()) {
          return;
        }
        m_buffer.insert(*text, EditKind::Discrete);
        refreshEditedText();
        const auto onChange = m_onChange;
        if (onChange) {
          const std::string value = m_buffer.text();
          onChange(value);
        }
      });
      return;
    }
  } else if (KeySymbol::isBackspace(sym)) {
    changed = selected ? eraseSelection()
                       : m_buffer.erase(ctrl ? m_buffer.previousWordStart(caret) : m_buffer.previousChar(caret), caret);
  } else if (KeySymbol::isDelete(sym)) {
    changed = selected ? eraseSelection()
                       : m_buffer.erase(caret, ctrl ? m_buffer.nextWordEnd(caret) : m_buffer.nextChar(caret));
  } else if (KeySymbol::isLeft(sym) || KeySymbol::isRight(sym)) {
    ensureCursorStopsFresh();
    const bool left = KeySymbol::isLeft(sym);
    // Right-to-left runs put byte order and screen order apart; arrows follow the screen.
    const bool visual = !m_stops.inLogicalOrder();
    if (!shift && selected) {
      // Collapse to the selection edge on the arrow's side
      const std::size_t start = m_buffer.selectionStart();
      const std::size_t end = m_buffer.selectionEnd();
      const bool startOnLeft = !visual || m_stops.xAt(start) <= m_stops.xAt(end);
      m_buffer.moveCaret(left == startOnLeft ? start : end, false);
    } else if (visual) {
      m_buffer.moveCaret(m_stops.adjacentOnScreen(caret, left, ctrl), shift);
    } else if (ctrl) {
      m_buffer.moveCaret(left ? m_buffer.previousWordStart(caret) : m_buffer.nextWordStart(caret), shift);
    } else {
      m_buffer.moveCaret(left ? m_buffer.previousChar(caret) : m_buffer.nextChar(caret), shift);
    }
  } else if (verticalNav) {
    ensureCursorStopsFresh();
    const bool up = KeySymbol::isUp(sym) || KeySymbol::isPageUp(sym);
    int lineDelta = up ? -1 : 1;
    if (KeySymbol::isPageUp(sym) || KeySymbol::isPageDown(sym)) {
      const int pageLines = std::max(1, static_cast<int>(std::floor(textViewportHeight() / currentLineHeight())));
      lineDelta *= pageLines;
    }
    if (!shift && selected) {
      m_buffer.moveCaret(up ? m_buffer.selectionStart() : m_buffer.selectionEnd(), false);
      m_goalCaretX.reset();
    } else {
      if (!m_goalCaretX.has_value()) {
        m_goalCaretX = m_stops.xAt(caret);
      }
      m_buffer.moveCaret(m_stops.verticalMove(caret, lineDelta, *m_goalCaretX), shift);
    }
  } else if (m_multiline && KeySymbol::isEnter(sym) && !preedit) {
    if (ctrl || (m_submitOnEnter && !shift)) {
      if (!submit()) {
        return;
      }
    } else {
      m_buffer.insert("\n", EditKind::Typing);
      changed = true;
    }
  } else if (KeySymbol::isHome(sym)) {
    const bool lineOnly = m_multiline && !ctrl;
    if (lineOnly) {
      ensureCursorStopsFresh();
    }
    m_buffer.moveCaret(lineOnly ? m_stops.lineStart(caret) : 0, shift);
  } else if (KeySymbol::isEnd(sym)) {
    const bool lineOnly = m_multiline && !ctrl;
    if (lineOnly) {
      ensureCursorStopsFresh();
    }
    m_buffer.moveCaret(lineOnly ? m_stops.lineEnd(caret) : textEnd, shift);
  } else if (validateMatch && !plainPrintableText) {
    if (!submit()) {
      return;
    }
  } else if (utf32 >= 0x20U && utf32 != 0x7FU) {
    // Printable character (skip DEL = 0x7F)
    const auto bytes = StringUtils::utf32ToUtf8(utf32);
    if (preedit) {
      m_buffer.setPreedit(bytes, -1, -1);
      insertedPreedit = true;
    } else {
      m_buffer.insert(bytes, EditKind::Typing);
      changed = true;
    }
  }

  if (removedPreedit || insertedPreedit || changed) {
    refreshEditedText();
    if (!notifyCompositionChanged()) {
      return;
    }
    if (changed && !preedit && m_onChange) {
      m_onChange(m_buffer.text());
    }
  } else {
    updateDisplayText();
    requestCaretUpdate();
    revealCursor();
    notifyTextInputStateChanged(TextInputChangeCause::Other);
    notifyCompositionChanged();
  }
}

void Input::refreshEditedText() {
  updateDisplayText();
  markTextContentChanged();
  revealCursor();
  notifyTextInputStateChanged(TextInputChangeCause::Other);
}

bool Input::notifyCompositionChanged() {
  const bool current = composing();
  if (current == m_reportedComposing) {
    return true;
  }
  m_reportedComposing = current;
  const std::weak_ptr<int> alive = m_aliveToken;
  const auto callback = m_onCompositionChange;
  if (callback) {
    callback(current);
  }
  return !alive.expired();
}

void Input::notifyTextInputStateChanged(TextInputChangeCause cause) {
  ++m_editRevision;
  if (m_textInputService == nullptr) {
    return;
  }
  m_textInputService->notifyClientStateChanged(this, cause);
}

void Input::applyVisualState() {
  const bool focused = m_inputArea != nullptr && m_inputArea->focused();
  const bool clearButtonHovered = m_clearButtonArea != nullptr && m_clearButtonArea->hovered();
  const bool inputHovered = m_enabled && ((m_inputArea != nullptr && m_inputArea->hovered()) || clearButtonHovered);
  const bool readOnly = isReadOnlyVisual();
  const float chromeScale = chromeScaleForControlHeight(m_controlHeight);

  if (m_frameVisible) {
    m_background->setVisible(true);
    const auto phase = interaction(inputHovered, m_enabled && m_inputArea && m_inputArea->pressed());
    const auto rest = colorSpecFromRole(m_surfaceRole, m_surfaceOpacity);
    const Color fill =
        focused ? resolved(ColorRole::Surface, m_surfaceOpacity) : resolveColorSpec(interactionFill(rest, phase));
    const Color border = m_invalid ? resolved(ColorRole::Error)
        : focused                  ? resolveColorSpec(focusRingColorSpec())
                                   : resolved(ColorRole::OutlineVariant);
    const float resolvedBorderWidth = focused ? Style::focusRingWidth
        : Style::inputBordersEnabled()        ? Style::borderWidth
                                              : 0.0F;

    m_background->setStyle(
        RoundedRectStyle{
            .fill = fill,
            .border = border,
            .fillMode = FillMode::Solid,
            .radius = Style::scaledRadius(Style::radiusMd, chromeScale),
            .softness = 1.0F,
            .borderWidth = resolvedBorderWidth,
        }
    );
  } else if (m_background != nullptr) {
    m_background->setVisible(false);
  }

  if (m_embeddedOnSolidPrimary && !m_frameVisible) {
    auto selectionStyleEmb = m_selectionRect->style();
    selectionStyleEmb.fill = resolved(ColorRole::Surface, 0.4F);
    selectionStyleEmb.fillMode = FillMode::Solid;
    selectionStyleEmb.radius = 2.0F;
    m_selectionRect->setStyle(selectionStyleEmb);
    for (auto* rect : m_selectionLineRects) {
      rect->setStyle(selectionStyleEmb);
    }

    auto cursorStyleEmb = m_cursor->style();
    cursorStyleEmb.fill = resolved(ColorRole::Surface);
    cursorStyleEmb.fillMode = FillMode::Solid;
    cursorStyleEmb.radius = 1.0F;
    m_cursor->setStyle(cursorStyleEmb);

    const bool showingPlaceholder = m_buffer.text().empty() && !m_placeholder.empty();
    if (m_invalid) {
      m_label->setColor(colorSpecFromRole(ColorRole::Error));
    } else if (showingPlaceholder) {
      m_label->setColor(colorSpecFromRole(ColorRole::OnPrimary, kPrimaryPlaceholderAlpha));
    } else if (readOnly) {
      m_label->setColor(colorSpecFromRole(ColorRole::OnPrimary, 0.65F));
    } else {
      m_label->setColor(colorSpecFromRole(ColorRole::OnPrimary));
    }
    const Color passwordGlyphEmb = m_invalid
        ? resolved(ColorRole::Error)
        : (showingPlaceholder ? resolved(ColorRole::OnPrimary, kPrimaryPlaceholderAlpha)
                              : (readOnly ? resolved(ColorRole::OnPrimary, 0.65F) : resolved(ColorRole::OnPrimary)));
    for (auto* glyph : m_passwordGlyphs) {
      glyph->setColor(passwordGlyphEmb);
    }
    if (m_clearButtonGlyph != nullptr) {
      m_clearButtonGlyph->setColor(resolved(ColorRole::OnPrimary, clearButtonHovered ? 1.0F : 0.72F));
    }
    return;
  }

  auto selectionStyle = m_selectionRect->style();
  selectionStyle.fill = resolved(ColorRole::Primary);
  selectionStyle.fillMode = FillMode::Solid;
  selectionStyle.radius = 2.0F;
  m_selectionRect->setStyle(selectionStyle);
  for (auto* rect : m_selectionLineRects) {
    rect->setStyle(selectionStyle);
  }

  auto cursorStyle = m_cursor->style();
  cursorStyle.fill = resolved(ColorRole::Primary);
  cursorStyle.fillMode = FillMode::Solid;
  cursorStyle.radius = 1.0F;
  m_cursor->setStyle(cursorStyle);

  const bool showingPlaceholder = m_buffer.text().empty() && !m_placeholder.empty();
  const ColorSpec textColor = m_invalid
      ? colorSpecFromRole(ColorRole::Error)
      : (showingPlaceholder
             ? colorSpecFromRole(ColorRole::OnSurfaceVariant, kPlaceholderAlpha)
             : (readOnly ? colorSpecFromRole(ColorRole::OnSurfaceVariant) : colorSpecFromRole(ColorRole::OnSurface)));
  m_label->setColor(textColor);
  const Color passwordGlyphColor = resolveColorSpec(textColor);
  for (auto* glyph : m_passwordGlyphs) {
    glyph->setColor(passwordGlyphColor);
  }
  if (m_clearButtonGlyph != nullptr) {
    m_clearButtonGlyph->setColor(resolved(clearButtonHovered ? ColorRole::OnSurface : ColorRole::OnSurfaceVariant));
  }
}

void Input::updateDisplayText() {
  if (m_buffer.text().empty() && !m_placeholder.empty()) {
    m_labelVisibleSlice.clear();
    m_label->setText(m_placeholder);
  } else if (passwordMasked()) {
    m_labelVisibleSlice.clear();
    m_label->setText(std::string{});
  } else {
    m_labelVisibleSlice.clear();
    m_label->setText(m_buffer.text());
  }
}

void Input::requestCaretUpdate() {
  if (m_multiline) {
    ensureCursorVisibleY();
  }
  updateInteractiveGeometry();
  updateCursorVisibility();
  markPaintDirty();
}

bool Input::isReadOnlyVisual() const noexcept {
  return m_inputArea != nullptr && (!m_inputArea->focusable() || !m_inputArea->enabled());
}

void Input::clearFromButton() {
  if (!m_inputArea->enabled()) {
    return;
  }
  const bool removedPreedit = m_buffer.removePreedit();
  const bool cleared = m_buffer.erase(0, m_buffer.text().size());
  if (!cleared && !removedPreedit) {
    return;
  }
  if (cleared) {
    m_scrollOffset = m_scrollOffsetY = 0.0F;
    m_goalCaretX.reset();
    m_clearButtonArea->setVisible(false);
  }
  updateDisplayText();
  updateInteractiveGeometry();
  applyVisualState();
  refreshEditedText();
  if (!notifyCompositionChanged()) {
    return;
  }
  if (cleared && m_onChange) {
    m_onChange(m_buffer.text());
  }
}

void Input::selectLineAtByteOffset(std::size_t offset) {
  m_buffer.select(m_stops.lineStart(offset), m_stops.lineEnd(offset));
}

void Input::extendPointerSelectionToByteOffset(std::size_t offset) {
  if (m_pointerSelectGranularity == PointerSelectGranularity::Character) {
    m_buffer.moveCaret(offset, true);
    return;
  }

  const bool word = m_pointerSelectGranularity == PointerSelectGranularity::Word;
  const std::size_t unitStart = word ? m_buffer.wordStart(offset) : m_stops.lineStart(offset);
  const std::size_t unitEnd = word ? m_buffer.wordEnd(offset) : m_stops.lineEnd(offset);
  m_buffer.select(std::min(m_pointerSelectPivotStart, unitStart), std::max(m_pointerSelectPivotEnd, unitEnd));
}

void Input::updateInteractiveGeometry() {
  if (m_cursor == nullptr || m_selectionRect == nullptr) {
    return;
  }

  if (m_multiline) {
    // Vertical scroll is maintained by the callers (ensureCursorVisibleY /
    // wheel / drag); this only places the nodes for the current offset.
    syncLabelScrollPosition();

    TextCursorStop stop{0.0F, 0.0F, currentLineHeight()};
    if (m_stops.wrapped()) {
      stop = m_stops.rectAt(m_buffer.caret());
    }
    m_cursor->setPosition(stop.x, stop.y + kMultilinePadV - m_scrollOffsetY);
    m_cursor->setFrameSize(kCursorWidth, std::max(1.0F, stop.height));

    m_selectionRect->setVisible(false);
    const std::vector<LayoutRect> lines = m_stops.selectionLines(m_label->font().size * kSelectionLineBreakStubEm);
    syncSelectionLineRects(lines.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
      RectNode* rect = m_selectionLineRects[i];
      rect->setPosition(lines[i].x, lines[i].y + kMultilinePadV - m_scrollOffsetY);
      rect->setFrameSize(std::max(1.0F, lines[i].width), std::max(1.0F, lines[i].height));
      rect->setVisible(true);
    }
    return;
  }

  const float previousScrollOffset = m_scrollOffset;
  const bool shouldRevealCursor =
      m_inputArea != nullptr && (m_inputArea->focused() || m_inputArea->pressed() || m_buffer.hasSelection());
  if (shouldRevealCursor) {
    ensureCursorVisible();
  } else {
    m_scrollOffset = restingScrollOffset();
  }
  if (std::abs(m_scrollOffset - previousScrollOffset) > 0.001F) {
    if (!labelSlicingEnabled()) {
      syncLabelScrollPosition();
      markPaintDirty();
    } else {
      if (!m_buffer.text().empty() && m_stops.visibleStart(m_scrollOffset) != m_labelVisibleStartByte) {
        markLayoutDirty();
      } else {
        syncLabelScrollPosition();
        markPaintDirty();
      }
    }
  }

  const float controlHeight = height() > 0.0F ? height() : m_controlHeight;
  const float maxCursorHeight = std::max(0.0F, controlHeight - kCursorPadV * 2.0F);
  const float cursorHeight =
      std::clamp(controlHeight * kCursorHeightRatio, std::min(kCursorMinHeight, maxCursorHeight), maxCursorHeight);
  const float cursorY = std::round((controlHeight - cursorHeight) * 0.5F);
  const float cursorX = m_stops.xAt(m_buffer.caret()) - m_scrollOffset + m_contentLeadSlack;
  m_cursor->setPosition(cursorX, cursorY);
  m_cursor->setFrameSize(kCursorWidth, cursorHeight);

  if (m_buffer.hasSelection() && m_stops.hasCharSpans()) {
    const std::vector<TextCharSpan> pieces = m_stops.selectionPieces();
    m_selectionRect->setVisible(false);
    syncSelectionLineRects(pieces.size());
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      RectNode* rect = m_selectionLineRects[i];
      rect->setPosition(pieces[i].left - m_scrollOffset + m_contentLeadSlack, cursorY);
      rect->setFrameSize(std::max(1.0F, pieces[i].right - pieces[i].left), cursorHeight);
      rect->setVisible(true);
    }
  } else if (m_buffer.hasSelection()) {
    syncSelectionLineRects(0);
    const float selX0 = m_stops.xAt(m_buffer.selectionStart()) - m_scrollOffset + m_contentLeadSlack;
    const float selX1 = m_stops.xAt(m_buffer.selectionEnd()) - m_scrollOffset + m_contentLeadSlack;
    m_selectionRect->setPosition(std::min(selX0, selX1), cursorY);
    m_selectionRect->setFrameSize(std::abs(selX1 - selX0), cursorHeight);
    m_selectionRect->setVisible(true);
  } else {
    syncSelectionLineRects(0);
    m_selectionRect->setVisible(false);
  }
}

void Input::ensureCursorVisible() {
  if (m_buffer.text().empty() || m_stops.empty()) {
    m_scrollOffset = 0.0F;
    return;
  }

  const float viewportWidth = textViewportWidth();
  if (viewportWidth <= 0.0F) {
    m_scrollOffset = 0.0F;
    return;
  }

  const float cursorContentX = m_stops.xAt(m_buffer.caret());
  const float revealPad = std::max(kCursorRevealPadding, kTextInnerInset);
  const float slack = m_contentLeadSlack;
  const float cursorVx = cursorContentX - m_scrollOffset + slack;
  const float leftEdge = revealPad;
  const float rightEdge = viewportWidth - revealPad - kCursorWidth;

  if (cursorVx < leftEdge) {
    m_scrollOffset = cursorContentX + slack - leftEdge;
  } else if (cursorVx > rightEdge) {
    m_scrollOffset = cursorContentX + slack - rightEdge;
  }

  clampScrollOffset();
}

void Input::clampScrollOffset() {
  if (m_buffer.text().empty() || m_stops.empty()) {
    m_scrollOffset = 0.0F;
    return;
  }
  const float textExtent = m_stops.extent();
  const float maxOffset = std::max(0.0F, textExtent - textViewportWidth() + kCursorWidth + kCursorRevealPadding);
  m_scrollOffset = std::clamp(m_scrollOffset, 0.0F, maxOffset);
}

float Input::textViewportHeight() const noexcept {
  const float h = height() > 0.0F ? height() : m_controlHeight;
  return std::max(0.0F, h - kMultilinePadV * 2.0F);
}

float Input::currentLineHeight() const noexcept {
  if (m_stops.wrapped()) {
    return std::max(1.0F, m_stops.rectAt(m_buffer.caret()).height);
  }
  return std::max(1.0F, m_label->font().size * 1.4F);
}

void Input::ensureCursorVisibleY() {
  if (!m_stops.wrapped()) {
    m_scrollOffsetY = 0.0F;
    return;
  }
  const float viewH = textViewportHeight();
  if (viewH <= 0.0F) {
    m_scrollOffsetY = 0.0F;
    return;
  }
  const TextCursorStop& stop = m_stops.rectAt(m_buffer.caret());
  if (stop.y < m_scrollOffsetY) {
    m_scrollOffsetY = stop.y;
  } else if (stop.y + stop.height > m_scrollOffsetY + viewH) {
    m_scrollOffsetY = stop.y + stop.height - viewH;
  }
  clampScrollOffsetY();
}

void Input::clampScrollOffsetY() {
  const float maxOffset = std::max(0.0F, m_stops.wrappedHeight() - textViewportHeight());
  m_scrollOffsetY = std::clamp(m_scrollOffsetY, 0.0F, maxOffset);
}

LayoutSize Input::doMeasure(Renderer& renderer, const LayoutConstraints& constraints) {
  const float minFromHint = m_minLayoutWidth > 0.0F ? m_minLayoutWidth : 0.0F;
  float assignW = width() > 0.0F ? width() : (minFromHint > 0.0F ? minFromHint : kMinWidth);
  if (constraints.hasExactWidth()) {
    assignW = std::max(constraints.maxWidth, minFromHint);
  }
  float assignH = m_multiline && height() > 0.0F ? height() : m_controlHeight;
  if (m_multiline && constraints.hasExactHeight()) {
    assignH = constraints.maxHeight;
  }
  setSize(assignW, assignH);
  if (m_textMetricsDirty) {
    rebuildCursorStops(renderer);
  }
  const float w = std::max(width(), minFromHint);
  return constraints.constrain(LayoutSize{.width = w, .height = assignH});
}

void Input::updateCursorVisibility() {
  const bool focused = m_inputArea != nullptr && m_inputArea->focused();
  m_cursor->setVisible(focused && m_cursorBlinkVisible);
}

void Input::revealCursor() {
  m_cursorBlinkVisible = true;
  updateCursorVisibility();
  markPaintDirty();
  if (m_inputArea != nullptr && m_inputArea->focused()) {
    m_cursorBlinkTimer.start(kCursorBlinkResumeDelay, [this] { startCursorBlink(); });
  } else {
    m_cursorBlinkTimer.stop();
  }
}

void Input::startCursorBlink() {
  m_cursorBlinkTimer.startRepeating(kCursorBlinkInterval, [this] {
    if (m_inputArea == nullptr || !m_inputArea->focused()) {
      stopCursorBlink();
      return;
    }
    m_cursorBlinkVisible = !m_cursorBlinkVisible;
    updateCursorVisibility();
    markPaintDirty();
  });
}

void Input::stopCursorBlink() {
  m_cursorBlinkTimer.stop();
  m_cursorBlinkVisible = false;
}

void Input::syncPasswordGlyphNodes(std::size_t count) {
  if (m_textViewport == nullptr) {
    return;
  }
  while (m_passwordGlyphs.size() > count) {
    auto* node = m_passwordGlyphs.back();
    m_textViewport->removeChild(node);
    m_passwordGlyphs.pop_back();
  }
  while (m_passwordGlyphs.size() < count) {
    auto glyph = std::make_unique<GlyphNode>();
    auto* glyphPtr = static_cast<GlyphNode*>(m_textViewport->insertChildAt(2, std::move(glyph)));
    m_passwordGlyphs.push_back(glyphPtr);
    // Animate the glyph entrance
    animatePasswordGlyphIn(*glyphPtr);
  }
}

void Input::animatePasswordGlyphIn(GlyphNode& glyph) {
  auto* animations = animationManager();
  if (animations == nullptr) {
    return;
  }

  constexpr float kStartScale = 0.15F;
  // Fraction of the animation over which the glyph fades in.
  constexpr float kFadeInFraction = 0.35F;
  // Three alternating swings (right, left, right), starting and ending at zero rotation.
  constexpr float kWobbleSwings = 3.0F;
  constexpr float kWobbleAmplitude = 0.45F; // radians, ~26 degrees

  glyph.setOpacity(0.0F);
  glyph.setScale(kStartScale);
  glyph.setRotation(0.0F);

  auto* glyphPtr = &glyph;
  // Driven linearly so each animated property carries its own curve. The owner is the glyph node, so a
  // backspace that destroys it cancels this animation.
  animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animNormal), Easing::Linear,
      [glyphPtr](float t) {
        const float scaleEase = applyEasing(Easing::EaseOutCubic, t);
        glyphPtr->setScale(kStartScale + (1.0F - kStartScale) * scaleEase);
        glyphPtr->setOpacity(applyEasing(Easing::EaseOutCubic, std::min(1.0F, t / kFadeInFraction)));

        // Rotation stays on even for the rotationally symmetric circle mask: a non-zero rotation is what makes
        // the glyph renderer skip pixel snapping, which would otherwise jump the glyph a whole pixel per frame.
        const float wobbleDecay = applyEasing(Easing::EaseOutCubic, 1.0F - t);
        const float wobble = kWobbleAmplitude * std::sin(t * kWobbleSwings * std::numbers::pi_v<float>) * wobbleDecay;
        glyphPtr->setRotation(wobble);
      },
      [glyphPtr] {
        glyphPtr->setOpacity(1.0F);
        glyphPtr->setScale(1.0F);
        glyphPtr->setRotation(0.0F);
      },
      glyphPtr
  );
}

float Input::textViewportWidth() const noexcept {
  const float w = width() > 0.0F ? width() : kMinWidth;
  const float textInset = m_horizontalPadding + kTextInnerInset;
  const float rightInset = clearButtonVisible() ? clearButtonTextReserveWidth() : textInset;
  return std::max(0.0F, w - textInset - rightInset);
}

bool Input::clearButtonVisible() const noexcept {
  return m_clearButtonEnabled && !m_buffer.text().empty() && !m_multiline;
}

float Input::clearButtonHitWidth() const noexcept {
  if (!clearButtonVisible()) {
    return 0.0F;
  }
  const float h = height() > 0.0F ? height() : m_controlHeight;
  return m_clearButtonWidth > 0.0F ? m_clearButtonWidth : std::max(0.0F, h);
}

float Input::clearButtonTextReserveWidth() const noexcept {
  if (!clearButtonVisible()) {
    return 0.0F;
  }
  const float clearGlyphSize = std::round(m_label->font().size * kClearGlyphScale);
  return clearButtonHitWidth() * 0.5F + clearGlyphSize * 0.5F + kTextInnerInset;
}

void Input::syncSelectionLineRects(std::size_t count) {
  if (m_textViewport == nullptr) {
    return;
  }
  while (m_selectionLineRects.size() > count) {
    auto* node = m_selectionLineRects.back();
    m_textViewport->removeChild(node);
    m_selectionLineRects.pop_back();
  }
  while (m_selectionLineRects.size() < count) {
    auto rect = std::make_unique<RectNode>();
    rect->setStyle(m_selectionRect != nullptr ? m_selectionRect->style() : RoundedRectStyle{});
    rect->setOpacity(0.3F);
    rect->setVisible(false);
    auto* rectPtr = static_cast<RectNode*>(m_textViewport->insertChildAt(0, std::move(rect)));
    m_selectionLineRects.push_back(rectPtr);
  }
}

bool Input::labelSlicingEnabled() const noexcept {
  // A slice is laid out on its own, which only lines up with the full-text stops when every stop
  // advances left to right with the byte offset.
  return !Style::rtl() && m_stops.inLogicalOrder();
}

float Input::restingScrollOffset() const {
  // An unfocused field shows the logical start of its value, which is the right end of RTL text.
  if (!m_stops.rightToLeftLine()) {
    return 0.0F;
  }
  return std::max(0.0F, m_stops.extent() - textViewportWidth());
}
