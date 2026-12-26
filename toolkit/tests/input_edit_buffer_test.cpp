#include "tests/test_check.h"
#include "ui/controls/input/edit_buffer.h"

#include <string>
#include <string_view>

namespace {
  void type(EditBuffer& buffer, std::string_view characters) {
    for (const char character : characters) {
      buffer.insert(std::string(1, character), EditKind::Typing);
    }
  }
} // namespace

int main() {
  // Words: letters, digits, '_' and every multi-byte character.
  {
    EditBuffer buffer;
    buffer.setText("foo_1, žluť 🐈!");
    const std::size_t end = buffer.text().size();
    const std::size_t zlut = 7;
    const std::size_t cat = zlut + 7;
    TEST_CHECK(buffer.previousWordStart(end) == cat);
    TEST_CHECK(buffer.previousWordStart(cat) == zlut);
    TEST_CHECK(buffer.previousWordStart(zlut) == 0);
    TEST_CHECK(buffer.previousWordStart(0) == 0);
    TEST_CHECK(buffer.nextWordStart(0) == zlut);
    TEST_CHECK(buffer.nextWordStart(cat) == end);
    TEST_CHECK(buffer.nextWordEnd(0) == 5);
    TEST_CHECK(buffer.nextWordEnd(5) == zlut + 6);
    TEST_CHECK(buffer.wordStart(zlut + 3) == zlut && buffer.wordEnd(zlut + 3) == zlut + 6);
    TEST_CHECK(buffer.wordStart(5) == 5 && buffer.wordEnd(5) == 6);
    TEST_CHECK(buffer.wordStart(end) == end - 1 && buffer.wordEnd(end) == end);
  }

  // Characters are stepped over whole, and positions inside one move to its end.
  {
    EditBuffer buffer;
    buffer.setText("aé🐈");
    TEST_CHECK(buffer.nextChar(1) == 3 && buffer.nextChar(3) == 7 && buffer.nextChar(7) == 7);
    TEST_CHECK(buffer.previousChar(7) == 3 && buffer.previousChar(3) == 1 && buffer.previousChar(0) == 0);
    buffer.moveCaret(4, false);
    TEST_CHECK(buffer.caret() == 7 && !buffer.hasSelection());
    buffer.moveCaret(2, true);
    TEST_CHECK(buffer.selectedText() == "🐈" && buffer.anchor() == 7);
    TEST_CHECK(buffer.erase(buffer.previousChar(3), 3));
    TEST_CHECK(buffer.text() == "a🐈" && buffer.caret() == 1);
    TEST_CHECK(!buffer.erase(1, 1));
  }

  // Inserting replaces a selection in either direction, and undo restores that direction.
  {
    EditBuffer buffer;
    buffer.setText("one two");
    buffer.select(7, 4);
    buffer.insert("ž", EditKind::Typing);
    TEST_CHECK(buffer.text() == "one ž" && buffer.caret() == 6 && !buffer.hasSelection());
    TEST_CHECK(buffer.undo());
    TEST_CHECK(buffer.text() == "one two" && buffer.anchor() == 7 && buffer.caret() == 4);
    TEST_CHECK(buffer.redo());
    TEST_CHECK(buffer.text() == "one ž" && buffer.caret() == 6);
    TEST_CHECK(!buffer.redo());
  }

  // A run of typing is one undo step; moving the caret or a discrete edit ends it, a new edit drops redo.
  {
    EditBuffer buffer;
    type(buffer, "abc");
    buffer.moveCaret(3, false);
    type(buffer, "de");
    buffer.erase(4, 5);
    TEST_CHECK(buffer.undo() && buffer.text() == "abcde");
    TEST_CHECK(buffer.undo() && buffer.text() == "abc");
    TEST_CHECK(buffer.undo() && buffer.text().empty());
    TEST_CHECK(!buffer.undo());
    TEST_CHECK(buffer.redo() && buffer.text() == "abc");
    type(buffer, "x");
    TEST_CHECK(!buffer.redo() && buffer.text() == "abcx");
  }

  // A secret text is one word, and turning secret forgets the history.
  {
    EditBuffer buffer;
    type(buffer, "foo bar");
    buffer.setSecret(true);
    TEST_CHECK(!buffer.undo());
    TEST_CHECK(buffer.previousWordStart(7) == 0 && buffer.nextWordStart(0) == 7);
    TEST_CHECK(buffer.wordStart(5) == 0 && buffer.wordEnd(1) == 7);
    TEST_CHECK(buffer.erase(0, 7) && !buffer.undo() && buffer.text().empty());
  }
  // Secret edits spanning inline storage, reallocations and overlapping input retain only the edited value.
  {
    EditBuffer buffer;
    buffer.setSecret(true);
    type(buffer, "prefix middle suffix");
    buffer.select(13, 7);
    buffer.insert(std::string(128, 'x'), EditKind::Typing);
    TEST_CHECK(buffer.text() == "prefix " + std::string(128, 'x') + " suffix");
    buffer.select(7, 135);
    buffer.insert("new", EditKind::Typing);
    TEST_CHECK(buffer.text() == "prefix new suffix" && buffer.caret() == 10);
    buffer.setText(std::string_view(buffer.text()).substr(7, 3));
    TEST_CHECK(buffer.text() == "new" && buffer.surrounding().text.empty());
    buffer.setText({});
    TEST_CHECK(buffer.text().empty() && !buffer.undo());
  }
  return 0;
}
