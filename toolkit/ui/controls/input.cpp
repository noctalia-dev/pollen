#include "ui/controls/input.h"

#include "core/deferred_call.h"
#include "core/input/key_chord.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "core/text_clipboard.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/core/color.h"
#include "render/core/render_styles.h"
#include "render/core/renderer.h"
#include "render/scene/glyph_node.h"
#include "render/scene/input_area.h"
#include "render/scene/rect_node.h"
#include "render/text/glyph_registry.h"
#include "ui/controls/input/text_view.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/string_utils.h"
#include "wayland/text_input_service.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <linux/input-event-codes.h>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <wayland-client-protocol.h>

namespace {

  TextClipboard* g_clipboard = nullptr;
  bool g_readlineShortcuts = false;
  std::function<bool(std::uint32_t, std::uint32_t)> g_validateKeyMatcher;

  constexpr float kMinWidth = 48.0F;
  constexpr float kClearGlyphScale = 0.85F;
  constexpr float kTextInnerInset = 3.0F;
  constexpr float kPlaceholderStrength = 0.68F;
  constexpr float kSelectionStrength = 0.3F;
  constexpr float kWheelScrollLines = 3.0F;
  constexpr float kDragScrollEdge = 12.0F;

  float chromeScaleForControlHeight(float controlHeight) noexcept {
    return std::max(0.1F, controlHeight / Style::controlHeight);
  }

  std::int32_t byteOffsetToProtocolInt(std::size_t value) {
    return static_cast<std::int32_t>(
        std::min<std::size_t>(value, static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()))
    );
  }

} // namespace

Input::Input() {
  // The text view reads the focus from the full-field input area, which sits above it.
  auto area = std::make_unique<InputArea>();
  m_inputArea = area.get();

  m_background = static_cast<RectNode*>(addChild(std::make_unique<RectNode>()));
  m_text = static_cast<InputTextView*>(addChild(std::make_unique<InputTextView>(m_buffer, *m_inputArea)));

  area->setFocusable(true);
  area->setTextInputClient(this);
  area->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT);
  area->setOnEnter([this](const InputArea::PointerData& /*data*/) { applyVisualState(); });
  area->setOnLeave([this] { applyVisualState(); });
  area->setOnFocusGain([this] {
    m_text->focusGained();
    applyVisualState();
    // Focus gain is delivered before pointer press in the same dispatch pass.
    // Defer scroll-to-caret so click placement sees the blurred scroll offset (0).
    const std::weak_ptr<int> alive = m_aliveToken;
    DeferredCall::callLater([this, alive] {
      if (alive.expired() || !m_inputArea->focused()) {
        return;
      }
      m_text->caretMoved();
    });
    if (m_onFocusGain) {
      m_onFocusGain();
    }
  });
  area->setOnFocusLoss([this] {
    const std::weak_ptr<int> alive = m_aliveToken;
    ++m_editRevision;
    const bool removedPreedit = m_buffer.removePreedit();
    m_text->focusLost();
    applyVisualState();
    if (removedPreedit) {
      textChanged();
    }
    const auto onSubmit = m_submitOnFocusLoss ? m_onSubmit : nullptr;
    const auto onFocusLoss = m_onFocusLoss;
    const std::string value = onSubmit ? m_buffer.text() : std::string{};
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
      const std::size_t byte = m_text->byteAt(data.localX - textInset(), data.localY);
      m_pointerSelection.press(m_text->stops(), byte, data.localX, data.localY, data.button);
      refreshCaret();
    }
  });
  area->setOnMotion([this](const InputArea::PointerData& data) {
    if (m_inputArea->pressed()) {
      dragSelection(data.localX, data.localY);
    }
  });
  area->setOnAxisHandler([this](const InputArea::PointerData& data) {
    if (data.axis != WL_POINTER_AXIS_VERTICAL_SCROLL || !m_inputArea->focused()) {
      return false;
    }
    if (m_text->multiline()) {
      // Pan the viewport without moving the caret.
      const float delta = data.scrollDelta(m_text->lineHeight() * kWheelScrollLines);
      if (delta == 0.0F || !m_text->scrollBy(delta)) {
        return false;
      }
      m_text->updateGeometry();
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
    refreshCaret();
    return true;
  });
  area->setOnKeyDown([this](const InputArea::KeyData& k) { handleKey(k.sym, k.utf32, k.modifiers, k.preedit); });
  addChild(std::move(area));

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

  resizeTextView();
  applyVisualState();
  m_paletteConn = paletteChanged().connect([this] { applyVisualState(); });
  m_inputBordersConn = Style::inputBordersChanged().connect([this] { applyVisualState(); });
  m_radiusConn = Style::cornerRadiusChanged().connect([this] { applyVisualState(); });
}

Input::~Input() {
  m_aliveToken.reset();
  if (m_textInputService != nullptr) {
    m_textInputService->clearFocusedClient(this);
  }
}

void Input::dragSelection(float x, float y) {
  m_goalCaretX.reset();
  const CaretStops& stops = m_text->stops();
  if (m_text->multiline()) {
    // Drag near the top/bottom edge pans the viewport a line per motion event.
    if (y <= kDragScrollEdge) {
      m_text->scrollBy(-m_text->lineHeight());
    } else if (y >= m_text->height() - kDragScrollEdge) {
      m_text->scrollBy(m_text->lineHeight());
    }
    m_pointerSelection.drag(stops, m_text->byteAt(x - textInset(), y));
    m_text->updateGeometry();
    m_text->showCaret();
    notifyTextInputStateChanged();
    return;
  }

  const float edge = std::max(kDragScrollEdge, m_horizontalPadding);
  const float nudge = std::max(4.0F, m_text->width() * 0.02F);
  std::size_t byte = 0;
  if (x <= edge) {
    m_text->scrollBy(-nudge);
    byte = m_buffer.previousChar(m_buffer.caret());
  } else if (x >= width() - edge) {
    m_text->scrollBy(nudge);
    byte = m_buffer.nextChar(m_buffer.caret());
  } else {
    byte = m_text->byteAt(x - textInset(), y);
  }
  m_pointerSelection.drag(stops, byte);
  refreshCaret();
}

void Input::setValue(std::string_view value) {
  m_buffer.setText(value);
  m_goalCaretX.reset();
  textChanged();
  notifyTextInputStateChanged();
  notifyCompositionChanged();
}

void Input::setPlaceholder(std::string_view placeholder) { m_text->setPlaceholder(placeholder); }

void Input::setFont(TextFont font) { m_text->setFont(std::move(font)); }

void Input::setFontSize(float size) { setFont(m_text->font().sized(size)); }

void Input::setTextAlign(TextAlign align) { m_text->setTextAlign(align); }

void Input::setPasswordMode(bool enabled) {
  // Mutually exclusive with multiline; multiline wins.
  if (enabled && m_text->multiline()) {
    return;
  }
  if (m_buffer.secret() == enabled) {
    return;
  }
  m_buffer.setSecret(enabled);
  m_passwordRevealed = false;
  m_text->setMasked(enabled);
  notifyTextInputStateChanged();
}

void Input::setPasswordStorage(EditBuffer::PasswordStorage& storage) {
  setMultiline(false);
  setPasswordMode(true);
  m_buffer.setPasswordStorage(storage);
  textChanged();
}

void Input::setPasswordRevealed(bool revealed) {
  if (!m_buffer.secret() || m_passwordRevealed == revealed) {
    return;
  }
  m_passwordRevealed = revealed;
  m_text->setMasked(!revealed);
  notifyTextInputStateChanged();
}

void Input::setMultiline(bool enabled) {
  if (m_text->multiline() == enabled) {
    return;
  }
  setPasswordMode(false);
  m_text->setMultiline(enabled);
  m_goalCaretX.reset();
  notifyTextInputStateChanged();
}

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

void Input::setMinLayoutWidth(float width) {
  const float next = std::max(0.0F, width);
  if (m_minLayoutWidth == next) {
    return;
  }
  m_minLayoutWidth = next;
  markLayoutDirty();
}

void Input::setWidthSample(std::string sample) {
  if (m_widthSample != sample) {
    m_widthSample = std::move(sample);
    markLayoutDirty();
  }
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

void Input::setPasswordMaskStyle(PasswordMaskStyle style) noexcept { PasswordMask::setVariant(style); }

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
  m_text->updateGeometry();
  m_text->showCaret();
  notifyTextInputStateChanged();
}

bool Input::cancelPreedit() {
  if (!m_buffer.removePreedit()) {
    return true;
  }
  textChanged();
  return notifyCompositionChanged();
}

TextInputState Input::textInputState() const {
  EditBuffer::Surrounding surrounding = m_buffer.surrounding();

  float caretX = 0.0F;
  float caretY = 0.0F;
  Node::absolutePosition(m_text, caretX, caretY);
  const LayoutRect caret = m_text->caretRect();
  caretX += caret.x;
  caretY += caret.y;

  const bool password = m_buffer.secret();
  return TextInputState{
      .surroundingText = password ? std::string{} : std::move(surrounding.text),
      .cursor = byteOffsetToProtocolInt(surrounding.caret),
      .anchor = byteOffsetToProtocolInt(surrounding.anchor),
      .cursorRectX = static_cast<std::int32_t>(std::round(caretX)),
      .cursorRectY = static_cast<std::int32_t>(std::round(caretY)),
      .cursorRectWidth = static_cast<std::int32_t>(std::max(1.0F, std::round(caret.width))),
      .cursorRectHeight = static_cast<std::int32_t>(std::max(1.0F, std::round(caret.height))),
      .purpose = password ? TextInputPurpose::Password : TextInputPurpose::Normal,
      .sendSurroundingText = !password,
      .sensitiveData = password,
      .hiddenText = m_text->masked(),
      .preeditVisible = !password,
  };
}

void Input::setInsertFilter(std::function<bool(std::string_view)> filter) { m_insertFilter = std::move(filter); }

void Input::insertText(std::string_view text) {
  if (!m_inputArea->enabled() || !cancelPreedit()) {
    return;
  }
  m_buffer.insert(text, EditKind::Discrete);
  refreshEditedText();
  const auto onChange = m_onChange;
  if (onChange) {
    const std::string value = m_buffer.text();
    onChange(value);
  }
}

void Input::textInputApplyEdit(const TextInputEdit& edit) {
  if (!m_inputArea->enabled()) {
    return;
  }
  if (edit.hasCommitText && !edit.commitText.empty() && m_insertFilter && !m_insertFilter(edit.commitText)) {
    textInputResetPreedit();
    return;
  }
  const std::weak_ptr<int> alive = m_aliveToken;
  ++m_editRevision;
  const EditBuffer::InputMethodResult result = m_buffer.applyInputMethodEdit(edit);
  if (result.textChanged || edit.submit) {
    textChanged();
    m_text->updateGeometry();
    m_text->showCaret();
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
  textChanged();
  m_text->updateGeometry();
  m_text->showCaret();
  notifyCompositionChanged();
}

void Input::textInputActivated(TextInputService& service) { m_textInputService = &service; }

void Input::textInputDeactivated(TextInputService& service) {
  if (m_textInputService == &service) {
    ++m_editRevision;
    m_textInputService = nullptr;
  }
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

  const bool verticalNav = m_text->multiline()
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
    textChanged();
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
    const std::string previousValue = m_onChange && !m_buffer.secret() ? m_buffer.text() : std::string{};
    const bool restored = undoShortcut ? m_buffer.undo() : m_buffer.redo();
    if (restored) {
      m_text->updateGeometry();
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
        if (!m_insertFilter || m_insertFilter(*text)) {
          insertText(*text);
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
    const CaretStops& stops = m_text->stops();
    const bool left = KeySymbol::isLeft(sym);
    // Right-to-left runs put byte order and screen order apart; arrows follow the screen.
    const bool visual = !stops.inLogicalOrder();
    if (!shift && selected) {
      // Collapse to the selection edge on the arrow's side
      const std::size_t start = m_buffer.selectionStart();
      const std::size_t end = m_buffer.selectionEnd();
      const bool startOnLeft = !visual || stops.xAt(start) <= stops.xAt(end);
      m_buffer.moveCaret(left == startOnLeft ? start : end, false);
    } else if (visual) {
      m_buffer.moveCaret(stops.adjacentOnScreen(caret, left, ctrl), shift);
    } else if (ctrl) {
      m_buffer.moveCaret(left ? m_buffer.previousWordStart(caret) : m_buffer.nextWordStart(caret), shift);
    } else {
      m_buffer.moveCaret(left ? m_buffer.previousChar(caret) : m_buffer.nextChar(caret), shift);
    }
  } else if (verticalNav) {
    const CaretStops& stops = m_text->stops();
    const bool up = KeySymbol::isUp(sym) || KeySymbol::isPageUp(sym);
    int lineDelta = up ? -1 : 1;
    if (KeySymbol::isPageUp(sym) || KeySymbol::isPageDown(sym)) {
      lineDelta *= m_text->linesPerPage();
    }
    if (!shift && selected) {
      m_buffer.moveCaret(up ? m_buffer.selectionStart() : m_buffer.selectionEnd(), false);
      m_goalCaretX.reset();
    } else {
      if (!m_goalCaretX.has_value()) {
        m_goalCaretX = stops.xAt(caret);
      }
      m_buffer.moveCaret(stops.verticalMove(caret, lineDelta, *m_goalCaretX), shift);
    }
  } else if (m_text->multiline() && KeySymbol::isEnter(sym) && !preedit) {
    if (ctrl || (m_submitOnEnter && !shift)) {
      if (!submit()) {
        return;
      }
    } else {
      m_buffer.insert("\n", EditKind::Typing);
      changed = true;
    }
  } else if (KeySymbol::isHome(sym)) {
    const bool lineOnly = m_text->multiline() && !ctrl;
    m_buffer.moveCaret(lineOnly ? m_text->stops().lineStart(caret) : 0, shift);
  } else if (KeySymbol::isEnd(sym)) {
    const bool lineOnly = m_text->multiline() && !ctrl;
    m_buffer.moveCaret(lineOnly ? m_text->stops().lineEnd(caret) : textEnd, shift);
  } else if (validateMatch && !plainPrintableText) {
    if (!submit()) {
      return;
    }
  } else if (utf32 >= 0x20U && utf32 != 0x7FU) {
    // Printable character (skip DEL = 0x7F)
    auto bytes = StringUtils::utf32ToUtf8(utf32);
    if (preedit) {
      m_buffer.setPreedit(bytes, -1, -1);
      insertedPreedit = true;
    } else if (!m_insertFilter || m_insertFilter(bytes)) {
      m_buffer.insert(bytes, EditKind::Typing);
      changed = true;
    }
    if (m_buffer.secret()) {
      explicit_bzero(bytes.data(), bytes.size());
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
    refreshCaret();
    notifyCompositionChanged();
  }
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

void Input::notifyTextInputStateChanged() {
  ++m_editRevision;
  if (m_textInputService == nullptr) {
    return;
  }
  m_textInputService->notifyClientStateChanged(this, TextInputChangeCause::Other);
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
    m_text->resetScroll();
    m_goalCaretX.reset();
    m_clearButtonArea->setVisible(false);
  }
  m_text->updateGeometry();
  applyVisualState();
  refreshEditedText();
  if (!notifyCompositionChanged()) {
    return;
  }
  if (cleared && m_onChange) {
    m_onChange(m_buffer.text());
  }
}

void Input::textChanged() {
  // The clear button takes room from the text only while there is text.
  resizeTextView();
  m_text->textChanged();
}

void Input::refreshEditedText() {
  textChanged();
  m_text->showCaret();
  notifyTextInputStateChanged();
}

void Input::refreshCaret() {
  m_text->caretMoved();
  m_text->showCaret();
  notifyTextInputStateChanged();
}

void Input::applyVisualState() {
  const bool focused = m_enabled && m_inputArea->focused();
  const bool clearButtonHovered = m_clearButtonArea->hovered();
  const auto paint = [this](ColorRole role, float strength = 1.0F) {
    return disabledColor(colorSpecFromRole(role), m_enabled ? strength : strength * Style::disabledAlpha);
  };

  m_background->setVisible(m_frameVisible);
  if (m_frameVisible) {
    const bool hovered = m_enabled && (m_inputArea->hovered() || clearButtonHovered);
    const auto phase = interaction(hovered, m_enabled && m_inputArea->pressed());
    const ColorSpec rest = scaleAlpha(paint(focused ? ColorRole::Surface : m_surfaceRole), m_surfaceOpacity);
    const Color fill = resolveColorSpec(focused ? rest : interactionFill(rest, phase));
    const Color border = resolveColorSpec(
        m_invalid     ? paint(ColorRole::Error)
            : focused ? focusRingColorSpec()
                      : paint(ColorRole::OutlineVariant)
    );
    const float resolvedBorderWidth = focused ? Style::focusRingWidth
        : Style::inputBordersEnabled()        ? Style::borderWidth
                                              : 0.0F;

    m_background->setStyle(
        RoundedRectStyle{
            .fill = fill,
            .border = border,
            .fillMode = FillMode::Solid,
            .radius = Style::scaledRadius(Style::radiusMd, chromeScaleForControlHeight(m_controlHeight)),
            .borderWidth = resolvedBorderWidth,
        }
    );
  }

  const bool readOnly = !m_inputArea->focusable() || !m_inputArea->enabled();
  ColorSpec text = paint(ColorRole::OnSurface);
  if (m_invalid) {
    text = paint(ColorRole::Error);
  } else if (m_text->showsPlaceholder()) {
    text = paint(ColorRole::OnSurfaceVariant, kPlaceholderStrength);
  } else if (readOnly) {
    text = paint(ColorRole::OnSurfaceVariant);
  }
  m_text->setColors({
      .text = text,
      .caret = resolveColorSpec(paint(ColorRole::Primary)),
      .selection = resolveColorSpec(paint(ColorRole::Primary, kSelectionStrength)),
  });
  m_clearButtonGlyph->setColor(
      resolveColorSpec(paint(clearButtonHovered ? ColorRole::OnSurface : ColorRole::OnSurfaceVariant))
  );
}

void Input::doLayout(Renderer& renderer) {
  const float fallbackWidth = m_minLayoutWidth > 0.0F ? m_minLayoutWidth : kMinWidth;
  const float w = std::max(width() > 0.0F ? width() : fallbackWidth, m_minLayoutWidth);
  // Multiline keeps whatever height layout assigned (explicit or flex-grown)
  // instead of forcing the single-line control height.
  const float h = m_text->multiline() && height() > 0.0F ? height() : m_controlHeight;
  setSize(w, h);

  m_background->setPosition(0.0F, 0.0F);
  m_background->setFrameSize(w, h);

  m_text->setPosition(textInset(), 0.0F);
  resizeTextView();
  m_text->layout(renderer);

  m_inputArea->setPosition(0.0F, 0.0F);
  m_inputArea->setFrameSize(w, h);

  const float buttonSize = clearButtonHitWidth();
  m_clearButtonArea->setVisible(clearButtonVisible());
  m_clearButtonArea->setPosition(std::max(0.0F, w - buttonSize), 0.0F);
  m_clearButtonArea->setFrameSize(buttonSize, h);

  const float clearGlyphSize = std::round(m_text->font().size * kClearGlyphScale);
  const auto metrics = renderer.measureGlyph(m_clearButtonGlyph->codepoint(), clearGlyphSize);
  const float glyphCenterX = (metrics.left + metrics.right) * 0.5F;
  const float glyphInkCenter = (metrics.top + metrics.bottom) * 0.5F;
  m_clearButtonGlyph->setFontSize(clearGlyphSize);
  m_clearButtonGlyph->setPosition(buttonSize * 0.5F - glyphCenterX, h * 0.5F - glyphInkCenter);

  applyVisualState();
}

LayoutSize Input::doMeasure(Renderer& renderer, const LayoutConstraints& constraints) {
  const float fallbackWidth = m_minLayoutWidth > 0.0F ? m_minLayoutWidth : kMinWidth;
  float assignW = width() > 0.0F ? width() : fallbackWidth;
  if (constraints.hasExactWidth()) {
    assignW = std::max(constraints.maxWidth, m_minLayoutWidth);
  } else if (!m_widthSample.empty()) {
    const float sample = renderer.measureText(m_widthSample, m_text->font()).width;
    assignW = std::max(fallbackWidth, std::ceil(sample) + 2 * textInset() + Style::spaceXs);
  }
  const bool multiline = m_text->multiline();
  float assignH = multiline && height() > 0.0F ? height() : m_controlHeight;
  if (multiline && constraints.hasExactHeight()) {
    assignH = constraints.maxHeight;
  }
  setSize(assignW, assignH);
  resizeTextView();
  m_text->measureText(renderer);
  return constraints.constrain(LayoutSize{.width = std::max(width(), m_minLayoutWidth), .height = assignH});
}

float Input::textInset() const noexcept { return m_horizontalPadding + kTextInnerInset; }

void Input::resizeTextView() {
  const float w = width() > 0.0F ? width() : kMinWidth;
  const float rightInset = clearButtonVisible() ? clearButtonTextReserveWidth() : textInset();
  m_text->setSize(std::max(0.0F, w - textInset() - rightInset), height() > 0.0F ? height() : m_controlHeight);
}

bool Input::clearButtonVisible() const noexcept {
  return m_clearButtonEnabled && !m_buffer.text().empty() && !m_text->multiline();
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
  const float clearGlyphSize = std::round(m_text->font().size * kClearGlyphScale);
  return clearButtonHitWidth() * 0.5F + clearGlyphSize * 0.5F + kTextInnerInset;
}
