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
  constexpr float kLineYEpsilon = 0.5F;

  bool sameLineY(float a, float b) noexcept { return std::abs(a - b) < kLineYEpsilon; }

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
          ? pointToByteOffset(data.localX - textStartX, data.localY - kMultilinePadV + m_scrollOffsetY)
          : xToByteOffset(data.localX - textStartX + m_scrollOffset - m_contentLeadSlack);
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
            pointToByteOffset(data.localX - textStartX, data.localY - kMultilinePadV + m_scrollOffsetY);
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
        offset = xToByteOffset(data.localX - textStartX + m_scrollOffset - m_contentLeadSlack);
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
  m_stopsBuiltForWidth = -1.0F;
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

void Input::rebuildCursorStopsFull(Renderer& renderer) {
  const bool showPasswordGlyphs = passwordMasked() && !m_buffer.text().empty();

  m_stopByte.clear();
  m_stopX.clear();
  m_stopRect.clear();
  m_charSpans.clear();
  m_stopByte.push_back(0);
  m_stopX.push_back(0.0F);
  m_stopsInLogicalOrder = true;
  m_stopsBuiltForWidth = textViewportWidth();
  m_multilineLabelX = 0.0F;

  if (m_buffer.text().empty()) {
    if (m_multiline) {
      m_stopRect.push_back(TextCursorStop{0.0F, 0.0F, renderer.fontRowExtent(m_label->font())});
    }
    return;
  }

  const float passwordCellSize = showPasswordGlyphs ? std::round(m_label->font().size * kPasswordGlyphScale) : 0.0F;
  std::size_t pos = 0;
  float maskX = 0.0F;
  while (pos < m_buffer.text().size()) {
    pos = m_buffer.nextChar(pos);
    m_stopByte.push_back(pos);
    if (showPasswordGlyphs) {
      maskX += passwordCellSize;
      m_stopX.push_back(maskX);
    }
  }
  if (m_multiline) {
    renderer.measureTextCursorStopsWrapped(
        m_buffer.text(), m_label->font(), m_stopByte, m_stopsBuiltForWidth, m_stopRect
    );
    if (m_stopRect.size() != m_stopByte.size()) {
      m_stopRect.assign(m_stopByte.size(), TextCursorStop{0.0F, 0.0F, m_label->font().size});
    }
    m_stopX.resize(m_stopRect.size());
    for (std::size_t i = 0; i < m_stopRect.size(); ++i) {
      m_stopX[i] = m_stopRect[i].x;
    }
    // The stops are in layout coordinates, but the label draws from its leftmost line: when every line is
    // right-aligned (RTL paragraphs in an LTR UI) that line starts inside the viewport.
    m_multilineLabelX = renderer.measureText(m_buffer.text(), m_label->font(), m_stopsBuiltForWidth).alignOffsetX;
  } else if (!showPasswordGlyphs) {
    renderer.measureTextCursorStops(m_buffer.text(), m_label->font(), m_stopByte, m_stopX);
    if (m_stopX.size() != m_stopByte.size()) {
      m_stopX.assign(m_stopByte.size(), 0.0F);
    }
    m_stopsInLogicalOrder = std::ranges::is_sorted(m_stopX);
    if (!m_stopsInLogicalOrder) {
      renderer.measureTextCharSpans(m_buffer.text(), m_label->font(), m_stopByte, m_charSpans);
    }
  }
}

void Input::rebuildCursorStops(Renderer& renderer) {
  if (!m_textMetricsDirty) {
    return;
  }
  rebuildCursorStopsFull(renderer);
  m_textMetricsDirty = false;
}

void Input::recomputeContentLeadSlack(Renderer& renderer, float width, bool showClearButton) {
  m_contentLeadSlack = 0.0F;
  if (m_multiline || (m_textAlign != TextAlign::Center && !Style::rtl() && !valueLaidOutRtl())) {
    return;
  }

  const float textInset = m_horizontalPadding + kTextInnerInset;
  const float rightInset = showClearButton ? clearButtonTextReserveWidth() : textInset;
  const float viewportWidth = std::max(0.0F, width - textInset - rightInset);
  float textExtent = 0.0F;
  const bool showPasswordGlyphs = passwordMasked() && !m_buffer.text().empty();
  if (showPasswordGlyphs) {
    const std::size_t charCount = !m_stopByte.empty() ? m_stopByte.size() - 1 : 0;
    const float passwordCellSize = std::round(m_label->font().size * kPasswordGlyphScale);
    textExtent = static_cast<float>(charCount) * passwordCellSize;
  } else if (!m_buffer.text().empty() && !m_stopX.empty()) {
    textExtent = *std::ranges::max_element(m_stopX);
  } else if (m_buffer.text().empty() && !m_placeholder.empty()) {
    textExtent = renderer.measureText(m_placeholder, m_label->font()).width;
  }
  // An empty field without placeholder has zero extent but still places its caret by alignment.
  if (viewportWidth > 0.0F && (textExtent > 0.0F || m_buffer.text().empty()) && textExtent + 0.5F < viewportWidth) {
    m_contentLeadSlack = m_textAlign == TextAlign::Center ? std::round((viewportWidth - textExtent) * 0.5F)
                                                          : std::max(0.0F, viewportWidth - textExtent - kCursorWidth);
  }
}

std::size_t Input::visibleLabelStartByte() const {
  if (m_stopX.empty()) {
    return 0;
  }
  const float viewStart = m_scrollOffset;
  std::size_t startByte = 0;
  for (std::size_t i = 0; i < m_stopByte.size(); ++i) {
    if (m_stopX[i] <= viewStart + 0.5F) {
      startByte = m_stopByte[i];
    } else {
      break;
    }
  }
  return startByte;
}

std::size_t Input::visibleLabelEndByte(float contentWidth, std::size_t startByte) const {
  if (m_stopX.empty()) {
    return m_buffer.text().size();
  }
  const float originX = stopXForByte(startByte);
  const float endX = originX + contentWidth;
  for (std::size_t i = 1; i < m_stopByte.size(); ++i) {
    if (m_stopX[i] >= endX - 0.5F) {
      return m_stopByte[i];
    }
  }
  return m_buffer.text().size();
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
    sliceStart = visibleLabelStartByte();
    if (sliceStart > 0) {
      sliceStart = m_buffer.previousChar(sliceStart + 1);
    }
    sliceEnd = visibleLabelEndByte(sliceContentW, sliceStart);
  }
  if (sliceEnd <= sliceStart) {
    return;
  }

  const std::string slice = m_buffer.text().substr(sliceStart, sliceEnd - sliceStart);
  m_labelSliceOriginX = sliced ? stopXForByte(sliceStart) : 0.0F;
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
    m_label->setPosition(m_multilineLabelX, m_cachedLabelY - m_scrollOffsetY);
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
  if (m_multiline && m_stopsBuiltForWidth != textViewportWidth()) {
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
    charCount = !m_stopByte.empty() ? m_stopByte.size() - 1 : 0;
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
    const bool visual = !m_stopsInLogicalOrder;
    if (!shift && selected) {
      // Collapse to the selection edge on the arrow's side
      const std::size_t start = m_buffer.selectionStart();
      const std::size_t end = m_buffer.selectionEnd();
      const bool startOnLeft = !visual || stopXForByte(start) <= stopXForByte(end);
      m_buffer.moveCaret(left == startOnLeft ? start : end, false);
    } else if (visual) {
      m_buffer.moveCaret(visuallyAdjacentByte(caret, left, ctrl), shift);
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
      m_buffer.moveCaret(byteForVerticalMove(caret, lineDelta), shift);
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
    m_buffer.moveCaret(lineOnly ? lineStartForByte(caret) : 0, shift);
  } else if (KeySymbol::isEnd(sym)) {
    const bool lineOnly = m_multiline && !ctrl;
    if (lineOnly) {
      ensureCursorStopsFresh();
    }
    m_buffer.moveCaret(lineOnly ? lineEndForByte(caret) : textEnd, shift);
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
  m_buffer.select(lineStartForByte(offset), lineEndForByte(offset));
}

void Input::extendPointerSelectionToByteOffset(std::size_t offset) {
  if (m_pointerSelectGranularity == PointerSelectGranularity::Character) {
    m_buffer.moveCaret(offset, true);
    return;
  }

  const bool word = m_pointerSelectGranularity == PointerSelectGranularity::Word;
  const std::size_t unitStart = word ? m_buffer.wordStart(offset) : lineStartForByte(offset);
  const std::size_t unitEnd = word ? m_buffer.wordEnd(offset) : lineEndForByte(offset);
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
    if (multilineStopsValid()) {
      stop = m_stopRect[stopIndexForByte(m_buffer.caret())];
    }
    m_cursor->setPosition(stop.x, stop.y + kMultilinePadV - m_scrollOffsetY);
    m_cursor->setFrameSize(kCursorWidth, std::max(1.0F, stop.height));

    m_selectionRect->setVisible(false);
    updateMultilineSelection();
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
      std::size_t sliceStart = visibleLabelStartByte();
      if (sliceStart > 0) {
        sliceStart = m_buffer.previousChar(sliceStart + 1);
      }
      if (!m_buffer.text().empty() && sliceStart != m_labelVisibleStartByte) {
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
  const float cursorX = stopXForByte(m_buffer.caret()) - m_scrollOffset + m_contentLeadSlack;
  m_cursor->setPosition(cursorX, cursorY);
  m_cursor->setFrameSize(kCursorWidth, cursorHeight);

  if (m_buffer.hasSelection() && !m_charSpans.empty() && m_charSpans.size() + 1 == m_stopByte.size()) {
    // In bidi text a logical selection can cover several separate pieces on screen.
    std::vector<TextCharSpan> pieces;
    for (std::size_t i = 0; i < m_charSpans.size(); ++i) {
      if (m_stopByte[i] >= m_buffer.selectionStart() && m_stopByte[i] < m_buffer.selectionEnd()) {
        pieces.push_back(m_charSpans[i]);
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
    m_selectionRect->setVisible(false);
    syncSelectionLineRects(merged.size());
    for (std::size_t i = 0; i < merged.size(); ++i) {
      RectNode* rect = m_selectionLineRects[i];
      rect->setPosition(merged[i].left - m_scrollOffset + m_contentLeadSlack, cursorY);
      rect->setFrameSize(std::max(1.0F, merged[i].right - merged[i].left), cursorHeight);
      rect->setVisible(true);
    }
  } else if (m_buffer.hasSelection()) {
    syncSelectionLineRects(0);
    const float selX0 = stopXForByte(m_buffer.selectionStart()) - m_scrollOffset + m_contentLeadSlack;
    const float selX1 = stopXForByte(m_buffer.selectionEnd()) - m_scrollOffset + m_contentLeadSlack;
    m_selectionRect->setPosition(std::min(selX0, selX1), cursorY);
    m_selectionRect->setFrameSize(std::abs(selX1 - selX0), cursorHeight);
    m_selectionRect->setVisible(true);
  } else {
    syncSelectionLineRects(0);
    m_selectionRect->setVisible(false);
  }
}

void Input::ensureCursorVisible() {
  if (m_buffer.text().empty() || m_stopX.empty()) {
    m_scrollOffset = 0.0F;
    return;
  }

  const float viewportWidth = textViewportWidth();
  if (viewportWidth <= 0.0F) {
    m_scrollOffset = 0.0F;
    return;
  }

  const float cursorContentX = stopXForByte(m_buffer.caret());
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
  if (m_buffer.text().empty() || m_stopX.empty()) {
    m_scrollOffset = 0.0F;
    return;
  }
  const float textExtent = *std::ranges::max_element(m_stopX);
  const float maxOffset = std::max(0.0F, textExtent - textViewportWidth() + kCursorWidth + kCursorRevealPadding);
  m_scrollOffset = std::clamp(m_scrollOffset, 0.0F, maxOffset);
}

bool Input::multilineStopsValid() const noexcept {
  return !m_stopRect.empty() && m_stopRect.size() == m_stopByte.size();
}

std::size_t Input::stopIndexForByte(std::size_t bytePos) const {
  if (m_stopByte.empty()) {
    return 0;
  }
  const auto it = std::ranges::lower_bound(m_stopByte, bytePos);
  if (it == m_stopByte.end()) {
    return m_stopByte.size() - 1;
  }
  return static_cast<std::size_t>(it - m_stopByte.begin());
}

float Input::contentTextHeight() const noexcept {
  if (m_stopRect.empty()) {
    return 0.0F;
  }
  return m_stopRect.back().y + m_stopRect.back().height;
}

float Input::textViewportHeight() const noexcept {
  const float h = height() > 0.0F ? height() : m_controlHeight;
  return std::max(0.0F, h - kMultilinePadV * 2.0F);
}

float Input::currentLineHeight() const noexcept {
  if (multilineStopsValid()) {
    return std::max(1.0F, m_stopRect[stopIndexForByte(m_buffer.caret())].height);
  }
  return std::max(1.0F, m_label->font().size * 1.4F);
}

void Input::ensureCursorVisibleY() {
  if (!multilineStopsValid()) {
    m_scrollOffsetY = 0.0F;
    return;
  }
  const float viewH = textViewportHeight();
  if (viewH <= 0.0F) {
    m_scrollOffsetY = 0.0F;
    return;
  }
  const TextCursorStop& stop = m_stopRect[stopIndexForByte(m_buffer.caret())];
  if (stop.y < m_scrollOffsetY) {
    m_scrollOffsetY = stop.y;
  } else if (stop.y + stop.height > m_scrollOffsetY + viewH) {
    m_scrollOffsetY = stop.y + stop.height - viewH;
  }
  clampScrollOffsetY();
}

void Input::clampScrollOffsetY() {
  const float maxOffset = std::max(0.0F, contentTextHeight() - textViewportHeight());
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
  if (m_textMetricsDirty || m_stopByte.empty()) {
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

std::size_t Input::xToByteOffset(float localX) const {
  if (m_stopX.empty()) {
    return 0;
  }
  std::size_t best = 0;
  float bestDistance = std::abs(m_stopX.front() - localX);
  for (std::size_t i = 1; i < m_stopX.size(); ++i) {
    const float distance = std::abs(m_stopX[i] - localX);
    if (distance < bestDistance) {
      best = i;
      bestDistance = distance;
    }
  }
  return m_stopByte[best];
}

std::size_t Input::pointToByteOffset(float localX, float localY) const {
  if (!multilineStopsValid()) {
    return 0;
  }

  // Find the visual line containing localY (clamped to first/last line).
  std::size_t lineFirst = 0;
  std::size_t lineLast = 0;
  for (std::size_t i = 0; i < m_stopRect.size();) {
    std::size_t j = i;
    while (j + 1 < m_stopRect.size() && sameLineY(m_stopRect[j + 1].y, m_stopRect[i].y)) {
      ++j;
    }
    lineFirst = i;
    lineLast = j;
    const float bottom = m_stopRect[i].y + m_stopRect[i].height;
    if (localY < bottom || j + 1 >= m_stopRect.size()) {
      break;
    }
    i = j + 1;
  }

  // Nearest caret boundary by x within the line.
  std::size_t best = lineFirst;
  float bestDist = std::numeric_limits<float>::max();
  for (std::size_t i = lineFirst; i <= lineLast; ++i) {
    const float dist = std::abs(m_stopRect[i].x - localX);
    if (dist < bestDist) {
      bestDist = dist;
      best = i;
    }
  }

  // Clicking past the end of a soft-wrapped line targets the wrap boundary
  // (one past the line's last char start) rather than before the last char.
  if (best == lineLast && lineLast + 1 < m_stopRect.size() && localX > m_stopRect[lineLast].x) {
    const std::size_t byte = m_stopByte[lineLast];
    if (byte < m_buffer.text().size() && m_buffer.text()[byte] != '\n') {
      return m_stopByte[lineLast + 1];
    }
  }
  return m_stopByte[best];
}

std::size_t Input::lineStartForByte(std::size_t bytePos) const {
  if (!multilineStopsValid()) {
    return 0;
  }
  std::size_t idx = stopIndexForByte(bytePos);
  while (idx > 0 && sameLineY(m_stopRect[idx - 1].y, m_stopRect[idx].y)) {
    --idx;
  }
  return m_stopByte[idx];
}

std::size_t Input::lineEndForByte(std::size_t bytePos) const {
  if (!multilineStopsValid()) {
    return m_buffer.text().size();
  }
  std::size_t idx = stopIndexForByte(bytePos);
  while (idx + 1 < m_stopRect.size() && sameLineY(m_stopRect[idx + 1].y, m_stopRect[idx].y)) {
    ++idx;
  }
  const std::size_t byte = m_stopByte[idx];
  if (byte >= m_buffer.text().size() || m_buffer.text()[byte] == '\n') {
    // End-of-text stop, or the caret slot just before the newline: already the
    // visual end of this line.
    return byte;
  }
  // Soft-wrapped line: the end position is the wrap boundary one char further
  // (the caret renders at the next line's start, no cursor affinity).
  return idx + 1 < m_stopByte.size() ? m_stopByte[idx + 1] : byte;
}

std::size_t Input::byteForVerticalMove(std::size_t from, int lineDelta) {
  if (!multilineStopsValid() || lineDelta == 0) {
    return from;
  }
  const std::size_t fromIdx = stopIndexForByte(from);
  if (!m_goalCaretX.has_value()) {
    m_goalCaretX = m_stopRect[fromIdx].x;
  }

  // Distinct line tops, in stop order, plus the index of the current line.
  std::vector<float> lineYs;
  std::size_t currentLine = 0;
  for (std::size_t i = 0; i < m_stopRect.size(); ++i) {
    if (lineYs.empty() || !sameLineY(lineYs.back(), m_stopRect[i].y)) {
      lineYs.push_back(m_stopRect[i].y);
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
  for (std::size_t i = 0; i < m_stopRect.size(); ++i) {
    if (!sameLineY(m_stopRect[i].y, targetY)) {
      continue;
    }
    const float dist = std::abs(m_stopRect[i].x - *m_goalCaretX);
    if (dist < bestDist) {
      bestDist = dist;
      best = i;
    }
  }
  return m_stopByte[best];
}

void Input::updateMultilineSelection() {
  if (!m_buffer.hasSelection() || !multilineStopsValid()) {
    syncSelectionLineRects(0);
    return;
  }

  struct LineSpan {
    float x0 = 0.0F;
    float x1 = 0.0F;
    float y = 0.0F;
    float h = 0.0F;
  };
  std::vector<LineSpan> lines;
  const std::size_t i0 = stopIndexForByte(m_buffer.selectionStart());
  const std::size_t i1 = std::min(stopIndexForByte(m_buffer.selectionEnd()), m_stopRect.size() - 1);
  const float stub = m_label->font().size * kSelectionLineBreakStubEm;
  for (std::size_t i = i0; i < i1; ++i) {
    const TextCursorStop& a = m_stopRect[i];
    const TextCursorStop& b = m_stopRect[i + 1];
    // A char whose next boundary sits on another line ends its line; highlight
    // it with a short stub (its true advance is not in the stop data).
    const float boundaryX = sameLineY(a.y, b.y) ? b.x : a.x + stub;
    const float spanStart = std::min(a.x, boundaryX);
    const float spanEnd = std::max(a.x, boundaryX);
    if (!lines.empty() && sameLineY(lines.back().y, a.y)) {
      lines.back().x0 = std::min(lines.back().x0, spanStart);
      lines.back().x1 = std::max(lines.back().x1, spanEnd);
      lines.back().h = std::max(lines.back().h, a.height);
    } else {
      lines.push_back(LineSpan{spanStart, spanEnd, a.y, a.height});
    }
  }

  syncSelectionLineRects(lines.size());
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const LineSpan& span = lines[i];
    RectNode* rect = m_selectionLineRects[i];
    rect->setPosition(span.x0, span.y + kMultilinePadV - m_scrollOffsetY);
    rect->setFrameSize(std::max(1.0F, span.x1 - span.x0), std::max(1.0F, span.h));
    rect->setVisible(true);
  }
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

float Input::stopXForByte(std::size_t bytePos) const {
  for (std::size_t i = 0; i < m_stopByte.size(); ++i) {
    if (m_stopByte[i] == bytePos) {
      return m_stopX[i];
    }
  }
  return m_stopX.empty() ? 0.0F : m_stopX.back();
}

std::size_t Input::visuallyAdjacentByte(std::size_t bytePos, bool left, bool wordStart) const {
  // A word move lands on the nearest word start on screen; the logical next or previous one can sit
  // on the other side of the caret when it lies on a bidi run boundary.
  std::vector<std::size_t> wordStarts;
  if (wordStart) {
    std::size_t pos = 0;
    wordStarts.push_back(pos);
    while (pos < m_buffer.text().size()) {
      const std::size_t next = m_buffer.nextWordStart(pos);
      if (next == pos) {
        break;
      }
      pos = next;
      wordStarts.push_back(pos);
    }
  }
  const float fromX = stopXForByte(bytePos);
  std::size_t best = bytePos;
  float bestX = fromX;
  bool found = false;
  for (std::size_t i = 0; i < m_stopX.size() && i < m_stopByte.size(); ++i) {
    if (wordStart && !std::ranges::binary_search(wordStarts, m_stopByte[i])) {
      continue;
    }
    const float x = m_stopX[i];
    const bool ahead = left ? x < fromX - 0.5F : x > fromX + 0.5F;
    const bool closer = left ? x > bestX : x < bestX;
    if (ahead && (!found || closer)) {
      best = m_stopByte[i];
      bestX = x;
      found = true;
    }
  }
  return best;
}

bool Input::valueLaidOutRtl() const noexcept {
  // Pango resolves the paragraph direction from the text itself, independent of the UI direction. An RTL
  // paragraph places the logical start on its right edge and the logical end on its left.
  return !m_multiline && !passwordMasked() && m_stopX.size() > 1 && m_stopX.front() > m_stopX.back();
}

bool Input::labelSlicingEnabled() const noexcept {
  // A slice is laid out on its own, which only lines up with the full-text stops when every stop
  // advances left to right with the byte offset.
  return !Style::rtl() && m_stopsInLogicalOrder;
}

float Input::restingScrollOffset() const {
  // An unfocused field shows the logical start of its value, which is the right end of RTL text.
  if (!valueLaidOutRtl()) {
    return 0.0F;
  }
  return std::max(0.0F, *std::ranges::max_element(m_stopX) - textViewportWidth());
}
