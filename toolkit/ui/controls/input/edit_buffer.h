#pragma once

#include "ui/text_input_client.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Consecutive typing within a short window shares one undo step; a discrete edit always gets its own.
enum class EditKind : std::uint8_t {
  Typing,
  Discrete,
};

// The text being edited: value, caret, selection, uncommitted preedit and undo history, with no notion
// of how it is drawn. Positions are UTF-8 byte offsets; the caret and the anchor always sit on a
// character boundary inside the text. Moving the caret ends a run of typing.
class EditBuffer {
public:
  EditBuffer() = default;
  ~EditBuffer();

  EditBuffer(const EditBuffer&) = delete;
  EditBuffer& operator=(const EditBuffer&) = delete;

  [[nodiscard]] const std::string& text() const noexcept { return m_text; }
  [[nodiscard]] std::size_t caret() const noexcept { return m_caret; }
  [[nodiscard]] std::size_t anchor() const noexcept { return m_anchor; }
  [[nodiscard]] bool hasSelection() const noexcept { return m_anchor != m_caret; }
  [[nodiscard]] std::size_t selectionStart() const noexcept;
  [[nodiscard]] std::size_t selectionEnd() const noexcept;
  [[nodiscard]] std::string selectedText() const;
  [[nodiscard]] bool secret() const noexcept { return m_secret; }
  [[nodiscard]] bool composing() const noexcept { return m_preedit.has_value(); }

  // The text without the active preedit, which the input method sees as a caret at its place
  // (zwp_text_input_v3.set_surrounding_text).
  struct Surrounding {
    std::string text;
    std::size_t caret = 0;
    std::size_t anchor = 0;
  };
  [[nodiscard]] Surrounding surrounding() const;

  // A secret text (a password) is one single word, is wiped from memory when replaced, and keeps no edit
  // history, so the plaintext is never retained in a snapshot and can't be restored by an undo.
  void setSecret(bool secret);
  // An external password store receives committed edits in character positions. The control keeps
  // only one placeholder per code point, including in its callbacks and selection.
  struct PasswordStorage {
    virtual ~PasswordStorage() = default;
    virtual void replace(std::size_t start, std::size_t end, std::string_view text) = 0;
  };
  void setPasswordStorage(PasswordStorage& storage);
  // Replaces everything, history included, and puts the caret at the end.
  void setText(std::string_view text);

  void moveCaret(std::size_t position, bool extendSelection);
  void select(std::size_t anchor, std::size_t caret);

  // Replaces the selection as one undo step and leaves the caret behind the inserted text.
  void insert(std::string_view text, EditKind kind);
  // Removes the range as one undo step and leaves the caret there. False when the range is empty.
  bool erase(std::size_t start, std::size_t end);
  // False when there is nothing to restore.
  bool undo() { return restore(m_undo, m_redo); }
  bool redo() { return restore(m_redo, m_undo); }

  // Shows uncommitted text at the caret, over the selection. Negative cursors mean the end of the
  // preedit (begin) and the begin cursor (end).
  void setPreedit(std::string_view text, std::int32_t cursorBegin, std::int32_t cursorEnd);
  // Restores the text and the selection that the preedit covered. False without a preedit.
  bool removePreedit();

  struct InputMethodResult {
    bool textChanged = false;
    // The text without the new preedit, when the edit changed it for good.
    std::optional<std::string> committed;
  };
  InputMethodResult applyInputMethodEdit(const TextInputEdit& edit);

  [[nodiscard]] std::size_t previousChar(std::size_t position) const;
  [[nodiscard]] std::size_t nextChar(std::size_t position) const;
  // Bounds of the word (or the single other character) at the position.
  [[nodiscard]] std::size_t wordStart(std::size_t position) const;
  [[nodiscard]] std::size_t wordEnd(std::size_t position) const;
  [[nodiscard]] std::size_t previousWordStart(std::size_t position) const;
  [[nodiscard]] std::size_t nextWordStart(std::size_t position) const;
  [[nodiscard]] std::size_t nextWordEnd(std::size_t position) const;

private:
  struct Snapshot {
    std::string text;
    std::size_t caret = 0;
    std::size_t anchor = 0;

    bool operator==(const Snapshot&) const = default;
  };

  struct TypingRun {
    std::size_t caret = 0;
    std::chrono::steady_clock::time_point lastEdit;
  };

  struct Preedit {
    std::size_t start = 0;
    std::size_t length = 0;
    // The selection it covers; the offsets are relative to `start`.
    std::string replacedText;
    std::size_t replacedCaret = 0;
    std::size_t replacedAnchor = 0;
  };

  void wipe(std::size_t start, std::size_t end);
  void recordUndo(EditKind kind);
  bool restore(std::vector<Snapshot>& source, std::vector<Snapshot>& target);
  static void pushSnapshot(std::vector<Snapshot>& stack, Snapshot snapshot);
  void replaceRange(std::size_t start, std::size_t end, std::string_view text);
  void replaceSelection(std::string_view text);
  bool deleteSurrounding(std::uint32_t beforeLength, std::uint32_t afterLength);

  std::string m_text;
  std::size_t m_caret = 0;
  std::size_t m_anchor = 0;
  bool m_secret = false;
  PasswordStorage* m_passwordStorage = nullptr;
  std::optional<Preedit> m_preedit;
  std::vector<Snapshot> m_undo;
  std::vector<Snapshot> m_redo;
  // Set while the last edit was typing that a next character at the same place may join.
  std::optional<TypingRun> m_typingRun;
};
