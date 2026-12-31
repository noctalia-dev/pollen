#include "ui/controls/input/edit_buffer.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <utility>

namespace {

  constexpr std::size_t kUndoStackLimit = 100;
  constexpr auto kTypingUndoCoalesceWindow = std::chrono::milliseconds(1000);

  bool isWordCodepoint(const std::string& text, std::size_t bytePos) {
    if (bytePos >= text.size()) {
      return false;
    }

    const auto lead = static_cast<unsigned char>(text[bytePos]);
    if ((lead & 0x80U) != 0) {
      return true;
    }
    return std::isalnum(lead) != 0 || lead == '_';
  }

  bool isUtf8ContinuationByte(char value) noexcept { return (static_cast<unsigned char>(value) & 0xC0U) == 0x80U; }

  std::size_t clampToUtf8Start(std::string_view text, std::size_t pos) {
    pos = std::min(pos, text.size());
    while (pos > 0 && pos < text.size() && isUtf8ContinuationByte(text[pos])) {
      --pos;
    }
    return pos;
  }

  std::size_t clampToUtf8End(std::string_view text, std::size_t pos) {
    pos = std::min(pos, text.size());
    while (pos < text.size() && isUtf8ContinuationByte(text[pos])) {
      ++pos;
    }
    return pos;
  }

} // namespace

EditBuffer::~EditBuffer() { wipe(0, m_text.size()); }

std::size_t EditBuffer::selectionStart() const noexcept { return std::min(m_anchor, m_caret); }

std::size_t EditBuffer::selectionEnd() const noexcept { return std::max(m_anchor, m_caret); }

std::string EditBuffer::selectedText() const {
  return m_text.substr(selectionStart(), selectionEnd() - selectionStart());
}

EditBuffer::Surrounding EditBuffer::surrounding() const {
  Surrounding result{.text = m_secret ? std::string{} : m_text, .caret = m_caret, .anchor = m_anchor};
  if (m_preedit.has_value()) {
    const std::size_t start = m_preedit->start;
    const std::size_t end = start + m_preedit->length;
    if (!m_secret) {
      result.text.erase(start, m_preedit->length);
    }
    const auto adjustOffset = [start, end](std::size_t pos) {
      if (pos <= start) {
        return pos;
      }
      if (pos <= end) {
        return start;
      }
      return pos - (end - start);
    };
    result.caret = adjustOffset(result.caret);
    result.anchor = adjustOffset(result.anchor);
  }
  return result;
}

void EditBuffer::wipe(std::size_t start, std::size_t end) {
  if (m_secret) {
    explicit_bzero(m_text.data() + start, end - start);
  }
}

void EditBuffer::setSecret(bool secret) {
  if (!secret && m_passwordStorage) {
    setText({});
    m_passwordStorage = nullptr;
  }
  m_secret = secret;
  if (secret) {
    m_undo.clear();
    m_redo.clear();
    m_typingRun.reset();
  }
}

void EditBuffer::setPasswordStorage(PasswordStorage& storage) {
  setSecret(true);
  setText({});
  m_passwordStorage = &storage;
}

void EditBuffer::setText(std::string_view text) {
  replaceRange(0, m_text.size(), text);
  m_caret = m_anchor = m_text.size();
  m_preedit.reset();
  m_undo.clear();
  m_redo.clear();
  m_typingRun.reset();
}

void EditBuffer::moveCaret(std::size_t position, bool extendSelection) {
  const std::size_t caret = clampToUtf8End(m_text, position);
  select(extendSelection ? m_anchor : caret, caret);
}

void EditBuffer::select(std::size_t anchor, std::size_t caret) {
  m_anchor = clampToUtf8End(m_text, anchor);
  m_caret = clampToUtf8End(m_text, caret);
  m_typingRun.reset();
}

void EditBuffer::insert(std::string_view text, EditKind kind) {
  recordUndo(hasSelection() ? EditKind::Discrete : kind);
  replaceSelection(text);
  if (m_typingRun.has_value()) {
    m_typingRun->caret = m_caret;
  }
}

bool EditBuffer::erase(std::size_t start, std::size_t end) {
  if (start == end) {
    return false;
  }
  recordUndo(EditKind::Discrete);
  replaceRange(start, end, {});
  m_caret = m_anchor = start;
  return true;
}

void EditBuffer::replaceRange(std::size_t start, std::size_t end, std::string_view text) {
  const auto removed = end - start;
  if (m_passwordStorage) {
    const auto characters = std::ranges::count_if(text, [](char c) { return !isUtf8ContinuationByte(c); });
    m_passwordStorage->replace(start, end, text);
    m_text.replace(start, removed, static_cast<std::size_t>(characters), '*');
    return;
  }
  const auto size = m_text.size() - removed + text.size();
  if (m_secret && size > m_text.capacity()) {
    // std::string growth would free the old plaintext before we could clear it.
    std::string next;
    next.reserve(std::max(size, m_text.capacity() * 2));
    next.append(m_text, 0, start).append(text).append(m_text, end);
    wipe(0, m_text.size());
    m_text = std::move(next);
  } else if (m_secret && text.size() < removed) {
    // Move the suffix before wiping its old tail, while those bytes are still in bounds.
    if (!text.empty()) {
      std::memmove(m_text.data() + start, text.data(), text.size());
    }
    std::memmove(m_text.data() + start + text.size(), m_text.data() + end, m_text.size() - end);
    wipe(size, m_text.size());
    m_text.resize(size);
  } else {
    m_text.replace(start, removed, text);
  }
}

void EditBuffer::replaceSelection(std::string_view text) {
  const std::size_t start = selectionStart();
  const std::size_t suffix = m_text.size() - selectionEnd();
  replaceRange(start, selectionEnd(), text);
  m_caret = m_anchor = m_text.size() - suffix;
}

void EditBuffer::recordUndo(EditKind kind) {
  if (m_secret) {
    return;
  }

  const auto now = std::chrono::steady_clock::now();
  m_redo.clear();
  if (kind == EditKind::Typing
      && m_typingRun.has_value()
      && m_typingRun->caret == m_caret
      && now - m_typingRun->lastEdit <= kTypingUndoCoalesceWindow) {
    m_typingRun->lastEdit = now;
    return;
  }

  pushSnapshot(m_undo, Snapshot{.text = m_text, .caret = m_caret, .anchor = m_anchor});
  if (kind == EditKind::Typing) {
    m_typingRun = TypingRun{.caret = m_caret, .lastEdit = now};
  } else {
    m_typingRun.reset();
  }
}

void EditBuffer::pushSnapshot(std::vector<Snapshot>& stack, Snapshot snapshot) {
  if (!stack.empty() && stack.back() == snapshot) {
    return;
  }
  stack.push_back(std::move(snapshot));
  if (stack.size() > kUndoStackLimit) {
    stack.erase(stack.begin());
  }
}

bool EditBuffer::restore(std::vector<Snapshot>& source, std::vector<Snapshot>& target) {
  m_typingRun.reset();
  if (source.empty()) {
    return false;
  }

  Snapshot snapshot = std::move(source.back());
  source.pop_back();
  pushSnapshot(target, Snapshot{.text = std::move(m_text), .caret = m_caret, .anchor = m_anchor});
  m_text = std::move(snapshot.text);
  m_caret = snapshot.caret;
  m_anchor = snapshot.anchor;
  m_preedit.reset();
  return true;
}

void EditBuffer::setPreedit(std::string_view text, std::int32_t cursorBegin, std::int32_t cursorEnd) {
  // Restoring a covered selection would require retaining a second copy of the password.
  if (m_passwordStorage) {
    return;
  }
  const std::size_t start = selectionStart();
  m_preedit = Preedit{
      .start = start,
      .length = text.size(),
      .replacedText = selectedText(),
      .replacedCaret = m_caret - start,
      .replacedAnchor = m_anchor - start,
  };
  replaceSelection(text);
  const std::size_t caret = cursorBegin < 0 ? text.size() : clampToUtf8End(text, static_cast<std::size_t>(cursorBegin));
  const std::size_t anchor = cursorEnd < 0 ? caret : clampToUtf8End(text, static_cast<std::size_t>(cursorEnd));
  m_caret = start + caret;
  m_anchor = start + anchor;
}

bool EditBuffer::removePreedit() {
  const auto preedit = std::exchange(m_preedit, std::nullopt);
  if (!preedit.has_value()) {
    return false;
  }
  replaceRange(preedit->start, preedit->start + preedit->length, preedit->replacedText);
  m_caret = preedit->start + preedit->replacedCaret;
  m_anchor = preedit->start + preedit->replacedAnchor;
  return true;
}

EditBuffer::InputMethodResult EditBuffer::applyInputMethodEdit(const TextInputEdit& edit) {
  InputMethodResult result{.textChanged = removePreedit(), .committed = std::nullopt};
  if (edit.hasDelete || edit.hasCommitText) {
    recordUndo(EditKind::Discrete);
  }

  bool committed = edit.hasDelete && deleteSurrounding(edit.deleteBeforeLength, edit.deleteAfterLength);
  if (edit.hasCommitText && (hasSelection() || !edit.commitText.empty())) {
    replaceSelection(edit.commitText);
    committed = true;
  }
  if (committed) {
    result.textChanged = true;
    result.committed = m_text;
  }

  if (edit.hasPreedit && !edit.preeditText.empty()) {
    setPreedit(edit.preeditText, edit.preeditCursorBegin, edit.preeditCursorEnd);
    result.textChanged = true;
  }
  return result;
}

bool EditBuffer::deleteSurrounding(std::uint32_t beforeLength, std::uint32_t afterLength) {
  const std::size_t selectedStart = selectionStart();
  const std::size_t selectedEnd = selectionEnd();
  const std::size_t start = clampToUtf8Start(m_text, beforeLength > selectedStart ? 0 : selectedStart - beforeLength);
  const std::size_t end = clampToUtf8End(m_text, selectedEnd + static_cast<std::size_t>(afterLength));
  if (start == selectedStart && end == selectedEnd) {
    return false;
  }
  replaceRange(selectedEnd, end, {});
  replaceRange(start, selectedStart, {});
  m_caret -= selectedStart - start;
  m_anchor -= selectedStart - start;
  return true;
}

std::size_t EditBuffer::nextChar(std::size_t position) const { return clampToUtf8End(m_text, position + 1); }

std::size_t EditBuffer::previousChar(std::size_t position) const {
  position = std::min(position, m_text.size());
  return position == 0 ? 0 : clampToUtf8Start(m_text, position - 1);
}

std::size_t EditBuffer::wordStart(std::size_t position) const {
  if (m_secret) {
    return 0;
  }

  std::size_t pos = std::min(position, m_text.size());
  if (pos == m_text.size()) {
    pos = previousChar(pos);
  }

  if (!isWordCodepoint(m_text, pos)) {
    return pos;
  }

  while (pos > 0) {
    const std::size_t prev = previousChar(pos);
    if (!isWordCodepoint(m_text, prev)) {
      break;
    }
    pos = prev;
  }
  return pos;
}

std::size_t EditBuffer::wordEnd(std::size_t position) const {
  if (m_secret) {
    return m_text.size();
  }

  std::size_t pos = std::min(position, m_text.size());
  if (pos == m_text.size()) {
    pos = previousChar(pos);
  }

  if (!isWordCodepoint(m_text, pos)) {
    return nextChar(pos);
  }

  std::size_t end = nextChar(pos);
  while (isWordCodepoint(m_text, end)) {
    end = nextChar(end);
  }
  return end;
}

std::size_t EditBuffer::previousWordStart(std::size_t position) const {
  if (m_secret) {
    return 0;
  }

  std::size_t pos = std::min(position, m_text.size());
  while (pos > 0 && !isWordCodepoint(m_text, previousChar(pos))) {
    pos = previousChar(pos);
  }
  while (pos > 0 && isWordCodepoint(m_text, previousChar(pos))) {
    pos = previousChar(pos);
  }
  return pos;
}

std::size_t EditBuffer::nextWordStart(std::size_t position) const {
  if (m_secret) {
    return m_text.size();
  }

  std::size_t pos = std::min(position, m_text.size());
  while (isWordCodepoint(m_text, pos)) {
    pos = nextChar(pos);
  }
  while (pos < m_text.size() && !isWordCodepoint(m_text, pos)) {
    pos = nextChar(pos);
  }
  return pos;
}

std::size_t EditBuffer::nextWordEnd(std::size_t position) const {
  if (m_secret) {
    return m_text.size();
  }

  std::size_t pos = std::min(position, m_text.size());
  while (pos < m_text.size() && !isWordCodepoint(m_text, pos)) {
    pos = nextChar(pos);
  }
  while (isWordCodepoint(m_text, pos)) {
    pos = nextChar(pos);
  }
  return pos;
}
