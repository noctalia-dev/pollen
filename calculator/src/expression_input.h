#pragma once

#include "scientific/keys.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <span>
#include <string_view>

namespace calc {
  inline constexpr std::string_view operators[] = {"+", "−", "×", "÷", "-", "*", "/", "∕", "^"};
  inline constexpr std::string_view integerOperators[] = {"+", "−", "×", "÷", "-", "*",  "/",
                                                          "∕", "^", "&", "|", "%", "<<", ">>"};
  inline bool isOperation(std::string_view key) { return std::ranges::contains(operators, key); }

  enum class InputType { Invalid, Basic, Scientific };

  inline bool isFunction(std::string_view name) {
    auto matches = [name](const ScientificKey& key) {
      return key.input.ends_with('(') && key.input.substr(0, key.input.size() - 1) == name;
    };
    return std::ranges::any_of(scientificKeys, [&](const auto& pair) {
      return matches(pair.first) || matches(pair.second);
    });
  }

  // Classify a whole insertion before changing the selection. Only libqalculate
  // evaluates it. Avoid interpreting arbitrary identifiers as products of variables.
  inline InputType inputType(std::string_view text, std::string_view decimal) {
    auto type = InputType::Basic;
    bool hasDecimal = false;
    while (!text.empty()) {
      if (text.front() >= '0' && text.front() <= '9') {
        text.remove_prefix(1);
        continue;
      }
      if (!decimal.empty() && text.starts_with(decimal)) {
        if (hasDecimal) {
          return InputType::Invalid;
        }
        hasDecimal = true;
        text.remove_prefix(decimal.size());
        continue;
      }
      hasDecimal = false;
      if (std::string_view(" ()%").contains(text.front())) {
        text.remove_prefix(1);
        continue;
      }
      const auto op = std::ranges::find_if(operators, [&](auto token) { return text.starts_with(token); });
      if (op != std::end(operators)) {
        if (*op == "^") {
          type = InputType::Scientific;
        }
        text.remove_prefix(op->size());
        continue;
      }
      if (std::isalpha(static_cast<unsigned char>(text.front()))) {
        std::size_t n = 1;
        while (n < text.size() && std::isalpha(static_cast<unsigned char>(text[n]))) {
          ++n;
        }
        const auto word = text.substr(0, n);
        if (word == "Ans") {
          text.remove_prefix(n);
          continue;
        }
        if (word != "pi" && word != "e" && word != "E" && word != "i" && word != "ans") {
          // A function name may end in digits, as in log10.
          while (n < text.size() && std::isdigit(static_cast<unsigned char>(text[n]))) {
            ++n;
          }
          if (!StringUtils::trimLeftView(text.substr(n)).starts_with('(') || !isFunction(text.substr(0, n))) {
            return InputType::Invalid;
          }
        }
        text.remove_prefix(n);
      } else {
        constexpr std::string_view symbols[] = {"!", "π", "√", "∛", "²", "³", "∞"};
        const auto symbol = std::ranges::find_if(symbols, [&](auto token) { return text.starts_with(token); });
        if (symbol == std::end(symbols)) {
          return InputType::Invalid;
        }
        text.remove_prefix(symbol->size());
      }
      type = InputType::Scientific;
    }
    return type;
  }

  struct EditRange {
    std::size_t start;
    std::size_t end;
  };

  inline std::optional<EditRange> keypadRange(
      std::string_view text, EditRange selection, std::string_view key, std::string_view decimal,
      bool programmer = false
  ) {
    const auto binary =
        programmer ? std::span<const std::string_view>(integerOperators) : std::span<const std::string_view>(operators);
    auto left = text.substr(0, selection.start);
    const auto right = text.substr(selection.end);
    if (key == ".") {
      constexpr std::string_view digits = "0123456789";
      const auto last = left.find_last_not_of(digits);
      const auto next = right.find_first_not_of(digits);
      if ((last != left.npos && left.substr(0, last + 1).ends_with(decimal))
          || (next != right.npos && right.substr(next).starts_with(decimal))) {
        return std::nullopt;
      }
      return selection;
    }
    left = StringUtils::trimRightView(left);
    auto previous = [&]() -> std::string_view {
      for (auto op : binary) {
        if (left.ends_with(op)) {
          return op;
        }
      }
      return {};
    };
    auto op = previous();
    if (!programmer && key == "%") {
      if (left.empty()
          || left.ends_with('(')
          || left.ends_with('~')
          || !op.empty()
          || left.ends_with(key)
          || right.starts_with(key)) {
        return std::nullopt;
      }
      return selection;
    }

    // A minus after multiplication, division or exponentiation is a sign. Replacing the operation also
    // removes that sign, so 5 × − followed by + becomes 5 + (calculator-basic-input).
    if (op == "−" || op == "-") {
      if (key == "−") {
        return std::nullopt;
      }
      left = StringUtils::trimRightView(left.substr(0, left.size() - op.size()));
      selection.start = left.size();
      op = previous();
    }
    if (left.empty() || left.ends_with('(') || left.ends_with('~')) {
      if (key != "−") {
        return std::nullopt;
      }
    } else if (!op.empty()) {
      if (key != "−" || op == "+") {
        selection.start = left.size() - op.size();
      }
    }
    for (auto next : binary) {
      if (right.starts_with(next)) {
        selection.end += next.size();
        break;
      }
    }
    return selection;
  }
} // namespace calc
