#include "editor.h"

#include "core/input/key_chord.h"
#include "core/input/key_symbols.h"
#include "keypad.h"
#include "programmer/expression.h"
#include "scientific/input.h"
#include "ui/controls/input.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace calc {
  namespace {
    EditRange selection(const TextInputState& state) {
      return {
          static_cast<std::size_t>(std::min(state.cursor, state.anchor)),
          static_cast<std::size_t>(std::max(state.cursor, state.anchor))
      };
    }
  } // namespace

  ExpressionEditor::ExpressionEditor(std::string decimalPoint) : decimal(std::move(decimalPoint)) {}

  std::optional<std::string> ExpressionEditor::keyValue(Input& input, const KeyboardEvent& e, int base) {
    auto value = Keypad::valueFor(e, decimal);
    const bool printable = isPlainPrintableKey(e.utf32, e.modifiers, e.preedit);
    if (mode == Mode::Scientific && printable && (e.utf32 == '^' || e.utf32 == '!')) {
      value = static_cast<char>(e.utf32);
    }
    if (mode == Mode::Programmer && printable && e.utf32 < 128) {
      const auto ch = static_cast<char>(std::toupper(static_cast<unsigned char>(e.utf32)));
      if (ch == '<' || ch == '>') {
        value = std::string(2, ch);
      } else if (std::string_view("&|^~").contains(ch) || (base == 16 && ch >= 'A' && ch <= 'F')) {
        value = ch;
      }
      if (!value.empty() && value != "=" && !programmer::validInput(value, base)) {
        return std::nullopt;
      }
    }
    // In HEX the A is also a digit. Insert it immediately, then replace it
    // only if the user finishes typing Ans.
    if (mode != Mode::Scientific && printable && value.empty() && !KeySymbol::isSpace(e.sym)) {
      if (m_ansPrefix != AnsPrefix::An || (e.utf32 != 's' && e.utf32 != 'S')) {
        const bool start = e.utf32 == 'a' || e.utf32 == 'A';
        const bool middle = m_ansPrefix == AnsPrefix::A && (e.utf32 == 'n' || e.utf32 == 'N');
        m_ansPrefix = start ? AnsPrefix::A : middle ? AnsPrefix::An : AnsPrefix::None;
        return std::nullopt;
      }
      if (mode == Mode::Programmer && base == 16) {
        const auto state = input.textInputState();
        const auto cursor = selection(state).start;
        if (cursor == 0 || state.surroundingText[cursor - 1] != 'A') {
          return std::nullopt;
        }
        input.selectRange(cursor - 1, cursor);
      }
      value = "Ans";
    }
    if (!KeySymbol::isModifier(e.sym)) {
      m_ansPrefix = value == "A" ? AnsPrefix::A : AnsPrefix::None;
    }
    return value;
  }

  bool ExpressionEditor::prepareInsertion(Input& input, std::string_view text, bool accepted) const {
    // Clipboard reads are asynchronous. Only replace a confirmed calculation
    // once the actual insertion is known to be supported in the current mode.
    if (accepted) {
      if (text.find_first_not_of(' ') == text.npos) {
        return false;
      }
      input.selectAll();
    } else if (mode != Mode::Programmer && text.contains(decimal)) {
      const auto state = input.textInputState();
      const auto [start, end] = selection(state);
      auto combined = state.surroundingText;
      combined.replace(start, end - start, text);
      if (inputType(combined, decimal) == InputType::Invalid) {
        return false;
      }
    }
    return true;
  }

  void ExpressionEditor::negate(Input& input, bool accepted) const {
    if (accepted) {
      input.selectAll();
      input.insertText("−Ans");
      return;
    }
    const auto state = input.textInputState();
    const auto& text = state.surroundingText;
    const auto [start, end] = operandRange(text, selection(state), mode == Mode::Programmer);
    const auto prefix = std::string_view(text).substr(0, start);
    const std::string_view sign = prefix.ends_with('-') ? "-" : "−";
    if (prefix.ends_with(sign)) {
      const auto before = prefix.substr(0, start - sign.size());
      if (before.empty()
          || before.ends_with('(')
          || before.ends_with("×")
          || before.ends_with("÷")
          || before.ends_with('+')
          || before.ends_with("−")
          || before.ends_with('*')
          || before.ends_with('^')
          || (mode == Mode::Programmer
              && std::ranges::any_of(integerOperators, [before](auto op) { return before.ends_with(op); }))
          || before.ends_with('/')) {
        input.selectRange(start - sign.size(), end);
        input.insertText(text.substr(start, end - start));
        return;
      }
    }
    input.selectRange(start, end);
    input.insertText("−" + text.substr(start, end - start));
  }

  void ExpressionEditor::applyFunction(Input& input, const std::string& key, bool accepted) const {
    if (accepted) {
      input.selectAll();
    }
    const auto state = input.textInputState();
    const auto& text = state.surroundingText;
    const auto [start, end] = operandRange(text, selection(state), mode == Mode::Programmer);
    const auto operand = accepted ? "Ans" : text.substr(start, end - start);
    if (key == "~") {
      input.selectRange(start, end);
      input.insertText(state.cursor != state.anchor && !accepted ? "~(" + operand + ")" : "~" + operand);
      return;
    }
    const bool suffix = key == "²" || key == "³" || key == "!";
    if (suffix && (operand.empty() || (key == "!" && operand.ends_with('!')))) {
      return;
    }
    input.selectRange(start, end);
    if (suffix) {
      input.insertText(postfix(operand, key, state.cursor != state.anchor && !accepted));
      return;
    }
    // A reciprocal acts as a single operand even on the right of a division.
    const bool reciprocal = key == "1÷(";
    const auto prefix = reciprocal ? "(" + key : key;
    input.insertText(prefix + operand + (reciprocal ? "))" : ")"));
    if (operand.empty()) {
      const auto caret = start + prefix.size();
      input.selectRange(caret, caret);
    }
  }

  void ExpressionEditor::insert(Input& input, const std::string& key, bool accepted) const {
    if (key == "AC") {
      input.selectAll();
      input.insertText("");
    } else if (mode == Mode::Programmer && key == ".") {
      return;
    } else if (mode == Mode::Programmer && key == "~") {
      applyFunction(input, key, accepted);
    } else if (key == "±") {
      negate(input, accepted);
    } else {
      if (key == ")" && mode == Mode::Scientific) {
        const auto state = input.textInputState();
        const auto cursor = static_cast<std::size_t>(state.cursor);
        if (state.cursor == state.anchor
            && cursor < state.surroundingText.size()
            && state.surroundingText[cursor] == ')') {
          input.selectRange(cursor + 1, cursor + 1);
          return;
        }
      }
      if ((key.size() > 1 && key.ends_with('(')) || key == "²" || key == "³" || key == "!") {
        applyFunction(input, key, accepted);
        return;
      }
      const bool chain =
          mode == Mode::Programmer ? std::ranges::contains(integerOperators, key) : isOperation(key) || key == "%";
      if (accepted) {
        input.selectAll();
      } else if (chain || key == ".") {
        const auto state = input.textInputState();
        if (mode == Mode::Scientific && key == "^" && state.cursor != state.anchor) {
          const auto [start, end] = selection(state);
          input.insertText("(" + state.surroundingText.substr(start, end - start) + ")^");
          return;
        }
        const auto range = keypadRange(state.surroundingText, selection(state), key, decimal, mode == Mode::Programmer);
        if (!range) {
          return;
        }
        input.selectRange(range->start, range->end);
      }
      input.insertText((accepted && chain ? "Ans" : "") + (key == "." ? decimal : key));
    }
  }
} // namespace calc
