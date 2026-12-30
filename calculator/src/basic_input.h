#pragma once

#include "util/string_utils.h"

#include <optional>
#include <string_view>

namespace calc {
  inline constexpr std::string_view operators[] = {"+", "−", "×", "÷", "-", "*", "/", "∕"};

  // Never strip unsupported text out of a paste. Doing so could change the calculation.
  inline bool acceptsBasicText(std::string_view text, std::string_view decimal) {
    bool hasDecimal = false;
    while (!text.empty()) {
      if (text.front() >= '0' && text.front() <= '9') {
        text.remove_prefix(1);
        continue;
      }
      if (text.starts_with(decimal)) {
        if (hasDecimal || decimal.empty()) {
          return false;
        }
        hasDecimal = true;
        text.remove_prefix(decimal.size());
        continue;
      }
      hasDecimal = false;
      if (text.starts_with("Ans")) {
        text.remove_prefix(3);
      } else if (std::string_view(" ()%").contains(text.front())) {
        text.remove_prefix(1);
      } else {
        const auto op = std::ranges::find_if(operators, [&](auto token) { return text.starts_with(token); });
        if (op == std::end(operators)) {
          return false;
        }
        text.remove_prefix(op->size());
      }
    }
    return true;
  }

  struct EditRange {
    std::size_t start;
    std::size_t end;
  };

  inline std::optional<EditRange>
  keypadRange(std::string_view text, EditRange selection, std::string_view key, std::string_view decimal) {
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
      for (auto op : operators) {
        if (left.ends_with(op)) {
          return op;
        }
      }
      return {};
    };
    auto op = previous();
    if (key == "%") {
      if (left.empty() || left.ends_with('(') || !op.empty() || left.ends_with('%') || right.starts_with('%')) {
        return std::nullopt;
      }
      return selection;
    }

    // A minus after multiplication or division is a sign. Replacing the operation also
    // removes that sign, so 5 × − followed by + becomes 5 + (calculator-basic-input).
    if (op == "−" || op == "-") {
      if (key == "−") {
        return std::nullopt;
      }
      left = StringUtils::trimRightView(left.substr(0, left.size() - op.size()));
      selection.start = left.size();
      op = previous();
    }
    if (left.empty() || left.ends_with('(') || left.ends_with('^')) {
      if (key != "−") {
        return std::nullopt;
      }
    } else if (!op.empty()) {
      if (key != "−" || op == "+") {
        selection.start = left.size() - op.size();
      }
    }
    for (auto next : operators) {
      if (right.starts_with(next)) {
        selection.end += next.size();
        break;
      }
    }
    return selection;
  }
} // namespace calc
