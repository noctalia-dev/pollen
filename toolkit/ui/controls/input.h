#pragma once

#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "ui/controls/input/edit_buffer.h"
#include "ui/controls/input/password_mask.h"
#include "ui/controls/input/pointer_selection.h"
#include "ui/palette.h"
#include "ui/signal.h"
#include "ui/style.h"
#include "ui/text_input_client.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class TextClipboard;
class GlyphNode;
class InputArea;
class InputTextView;
class RectNode;

class Input : public Node, public TextInputClient {
public:
  using PasswordMaskStyle = PasswordMask::Variant;

  Input();
  ~Input() override;

  void setValue(std::string_view value);
  void setPlaceholder(std::string_view placeholder);
  void setFont(TextFont font);
  void setFontSize(float size);
  void setControlHeight(float height);
  void setHorizontalPadding(float padding);
  void setClearButtonEnabled(bool enabled);
  // Positive logical width; zero restores the height-based default.
  void setClearButtonWidth(float width);
  void setPasswordMode(bool enabled);
  // Attach an empty store before editing. The caller owns it for the duration of editing.
  void setPasswordStorage(EditBuffer::PasswordStorage& storage);
  /// Shows a password-mode value as plain text. Display only: the field keeps password semantics (no
  /// clipboard export, no undo history, sensitive text-input hints). Ignored outside password mode;
  /// entering or leaving password mode conceals the value again.
  void setPasswordRevealed(bool revealed);
  /// Multi-line editing: Enter inserts '\n' (Ctrl+Enter submits), the text wraps
  /// at the viewport width and scrolls vertically. The control keeps whatever
  /// height layout assigns (explicit height or flex-grown) instead of forcing
  /// the single-line control height. Mutually exclusive with password mode.
  void setMultiline(bool enabled);
  void setInvalid(bool invalid);
  void setFrameVisible(bool visible);
  void setMinLayoutWidth(float width);
  /// Fit a representative value without resizing as the user types.
  void setWidthSample(std::string sample);
  void setTextAlign(TextAlign align);
  void setOnChange(std::function<void(const std::string&)> callback);
  // Accept or reject each user insertion (typing, paste or input method) as a whole.
  void setInsertFilter(std::function<bool(std::string_view)> filter);
  // Replace the selection with application-provided text as a single undoable edit.
  void insertText(std::string_view text);
  void setOnCompositionChange(std::function<void(bool)> callback);
  void setOnSubmit(std::function<void(const std::string&)> callback);
  void setOnKeyEvent(std::function<bool(std::uint32_t sym, std::uint32_t modifiers)> callback);
  void setOnFocusLoss(std::function<void()> callback);
  void setOnFocusGain(std::function<void()> callback);
  void setSubmitOnFocusLoss(bool enabled);
  /// Multiline chat-style submit: Enter submits and Shift+Enter inserts a
  /// newline. Off (default), Enter inserts a newline and Ctrl+Enter submits.
  void setSubmitOnEnter(bool enabled);
  void setEnabled(bool enabled);
  void setSurfaceOpacity(float opacity);
  /// Unfocused frame fill. Fields on a SurfaceContainer card use Surface so they stand out; focus always fills with
  /// Surface.
  void setSurfaceRole(ColorRole role);
  bool enabled() const noexcept { return m_enabled; }
  bool passwordRevealed() const noexcept { return m_passwordRevealed; }
  void selectAll();
  // UTF-8 byte offsets advance to the next character boundary, preserving selection direction.
  void selectRange(std::size_t start, std::size_t end);

  // Set once at application startup; all Input instances use this for Ctrl+C/X/V.
  static void setTextClipboard(TextClipboard* clipboard) noexcept;
  static TextClipboard* textClipboard() noexcept;
  /// Submit invokes onSubmit only when this matcher returns true (Application wires ConfigService validate keybinds).
  static void setValidateKeyMatcher(std::function<bool(std::uint32_t sym, std::uint32_t modifiers)> matcher) noexcept;
  static void setPasswordMaskStyle(PasswordMaskStyle style) noexcept;
  /// Readline-style editing shortcuts for every Input (Ctrl+A moves to the start instead of selecting all).
  static void setReadlineShortcutsEnabled(bool enabled) noexcept;

  const std::string& value() const noexcept { return m_buffer.text(); }
  InputArea* inputArea() const noexcept { return m_inputArea; }
  bool composing() const noexcept { return m_buffer.composing(); }
  bool invalid() const noexcept { return m_invalid; }

  TextInputState textInputState() const override;
  void textInputApplyEdit(const TextInputEdit& edit) override;
  void textInputResetPreedit() override;
  void textInputActivated(TextInputService& service) override;
  void textInputDeactivated(TextInputService& service) override;

private:
  void doLayout(Renderer& renderer) override;
  LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override;
  void handleKey(std::uint32_t sym, std::uint32_t utf32, std::uint32_t modifiers, bool preedit = false);
  void dragSelection(float x, float y);
  void clearFromButton();
  // Drops an active composition. False when the composition callback destroyed this Input.
  bool cancelPreedit();
  // The buffer's text changed: resizes the visible area for the clear button and shows the new text.
  void textChanged();
  // The user changed the text, or a preedit left it: shows it with the caret and tells the input method.
  void refreshEditedText();
  // The same after moving the caret or the selection.
  void refreshCaret();
  void notifyTextInputStateChanged();
  bool notifyCompositionChanged();
  void applyVisualState();
  void resizeTextView();
  // Distance from the control's edge to the text.
  float textInset() const noexcept;
  bool clearButtonVisible() const noexcept;
  float clearButtonHitWidth() const noexcept;
  float clearButtonTextReserveWidth() const noexcept;

  EditBuffer m_buffer;
  PointerSelection m_pointerSelection{m_buffer};
  std::uint64_t m_editRevision = 0;
  // Sticky caret column for Up/Down runs.
  std::optional<float> m_goalCaretX;

  RectNode* m_background = nullptr;
  InputTextView* m_text = nullptr;
  InputArea* m_inputArea = nullptr;
  InputArea* m_clearButtonArea = nullptr;
  GlyphNode* m_clearButtonGlyph = nullptr;

  std::function<void(const std::string&)> m_onChange;
  std::function<bool(std::string_view)> m_insertFilter;
  std::function<void(bool)> m_onCompositionChange;
  bool m_reportedComposing = false;
  std::function<void(const std::string&)> m_onSubmit;
  std::function<bool(std::uint32_t, std::uint32_t)> m_onKeyEvent;
  std::function<void()> m_onFocusLoss;
  std::function<void()> m_onFocusGain;
  bool m_submitOnFocusLoss = false;
  bool m_submitOnEnter = false;
  float m_controlHeight = Style::controlHeight;
  float m_horizontalPadding = Style::spaceMd;
  float m_minLayoutWidth = 0.0F;
  std::string m_widthSample;
  float m_clearButtonWidth = 0.0F;
  bool m_clearButtonEnabled = false;
  bool m_passwordRevealed = false;
  bool m_invalid = false;
  bool m_frameVisible = true;
  ColorRole m_surfaceRole = ColorRole::SurfaceContainer;
  float m_surfaceOpacity = 1.0F;
  bool m_enabled = true;
  TextInputService* m_textInputService = nullptr;
  Signal<>::ScopedConnection m_paletteConn;
  Signal<>::ScopedConnection m_inputBordersConn;
  Signal<>::ScopedConnection m_radiusConn;

  // Detects synchronous self-destruction from user callbacks (onSubmit/onKeyEvent
  // can close a dialog that owns this Input). handleKey takes a weak_ptr to it and
  // bails before touching members if the callback tore us down.
  std::shared_ptr<int> m_aliveToken = std::make_shared<int>(0);
};
