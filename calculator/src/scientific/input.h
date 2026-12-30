#pragma once

#include "expression/input.h"

#include <string>

namespace calc {
  // Unary operations use the selection, or the operand at the caret. For a call,
  // include its name so squaring sin(30) squares the result, not the argument.
  inline EditRange operandRange(std::string_view text, EditRange range, bool programmer = false) {
    if (range.start != range.end) {
      return range;
    }
    auto left = StringUtils::trimRightView(text.substr(0, range.start));
    const auto end = left.size();
    while ((!programmer && left.ends_with('%')) || left.ends_with('!') || left.ends_with("²") || left.ends_with("³")) {
      left.remove_suffix(left.ends_with('%') || left.ends_with('!') ? 1 : 2);
    }
    if (left.ends_with(')')) {
      int depth = 1;
      left.remove_suffix(1);
      while (!left.empty() && depth > 0) {
        const auto ch = left.back();
        left.remove_suffix(1);
        depth += (ch == ')') - (ch == '(');
      }
      if (depth != 0) {
        return range;
      }
      const auto name = StringUtils::trimRightView(left);
      auto start = name.size();
      while (start && std::isdigit(static_cast<unsigned char>(name[start - 1]))) {
        --start;
      }
      while (start && std::isalpha(static_cast<unsigned char>(name[start - 1]))) {
        --start;
      }
      if (isFunction(name.substr(start))) {
        return {start, end};
      }
      for (const std::string_view root : {"√", "∛"}) {
        if (name.ends_with(root)) {
          return {name.size() - root.size(), end};
        }
      }
    } else {
      if (programmer && !left.ends_with("Ans")) {
        constexpr std::string_view hexadecimal = "0123456789ABCDEFabcdef";
        while (!left.empty() && hexadecimal.contains(left.back())) {
          left.remove_suffix(1);
        }
        return {left.size(), end};
      }
      for (const std::string_view constant : {"Ans", "ans", "π", "∞", "pi", "e", "i"}) {
        if (left.ends_with(constant)) {
          return {left.size() - constant.size(), end};
        }
      }
      constexpr std::string_view digits = "0123456789.,";
      while (!left.empty() && digits.contains(left.back())) {
        left.remove_suffix(1);
      }
      // Include the mantissa when the last digits are an exponent.
      if (left.size() < end) {
        auto prefix = left;
        for (const std::string_view sign : {"+", "-", "−"}) {
          if (prefix.ends_with(sign)) {
            prefix.remove_suffix(sign.size());
            break;
          }
        }
        if (prefix.size() >= 2
            && (prefix.ends_with('E') || prefix.ends_with('e'))
            && digits.contains(prefix[prefix.size() - 2])) {
          left = prefix.substr(0, prefix.size() - 1);
          while (!left.empty() && digits.contains(left.back())) {
            left.remove_suffix(1);
          }
        }
      }
      if (end == range.end) {
        while (range.end < text.size() && digits.contains(text[range.end])) {
          ++range.end;
        }
        return {left.size(), range.end};
      }
    }
    return {left.size(), end};
  }

  // Superscripts are read as one exponent by libqalculate. Group a previous
  // power before applying another postfix key (calculator-basic-input).
  inline std::string postfix(const std::string& operand, const std::string& key, bool selected) {
    if (selected || operand.ends_with("²") || operand.ends_with("³")) {
      return "(" + operand + ")" + key;
    }
    return operand + key;
  }
} // namespace calc
