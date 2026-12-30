#include "expression.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <utility>

namespace calc::programmer {
  namespace {
    using enum Problem::Kind;
    constexpr std::string_view digits = "0123456789ABCDEF";
    constexpr std::string_view symbols[] = {"<<", ">>", "−", "×", "÷", "∕", "Ans", "+", "-",
                                            "*",  "/",  "%", "&", "|", "^", "~",   "(", ")"};

    bool minus(std::string_view token) { return token == "-" || token == "−"; }

    std::string_view next(std::string_view& text) {
      text.remove_prefix(std::min(text.size(), text.find_first_not_of(' ')));
      if (text.empty()) {
        return {};
      }
      for (auto symbol : symbols) {
        if (text.starts_with(symbol)) {
          text.remove_prefix(symbol.size());
          return symbol;
        }
      }
      const auto length = text.find_first_not_of("0123456789abcdefABCDEF");
      const auto token = text.substr(0, std::max(std::size_t{1}, length));
      text.remove_prefix(token.size());
      return token;
    }

    Integer literal(std::string_view text, Format format, bool negative) {
      Word value = 0;
      const auto* const end = text.data() + text.size();
      const auto [last, error] = std::from_chars(text.data(), end, value, format.base);
      if (last != end || error == std::errc::invalid_argument) {
        return std::unexpected(Problem{Invalid});
      }
      // Only decimal has signed literals. Other bases describe the bits directly.
      const Word limit =
          format.base == 10 && format.isSigned ? (format.mask() >> 1) + (negative ? 1U : 0U) : format.mask();
      if (error != std::errc{} || value > limit) {
        return std::unexpected(Problem{Overflow});
      }
      return negative ? (-value & format.mask()) : value;
    }

    int precedence(std::string_view op) {
      if (op == "|") {
        return 1;
      }
      if (op == "^") {
        return 2;
      }
      if (op == "&") {
        return 3;
      }
      if (op == "<<" || op == ">>") {
        return 4;
      }
      if (op == "+" || minus(op)) {
        return 5;
      }
      if (op == "*" || op == "×" || op == "/" || op == "÷" || op == "∕" || op == "%") {
        return 6;
      }
      return 0;
    }

    Integer apply(Word left, std::string_view op, Word right, Format format) {
      if (op == "|") {
        return left | right;
      }
      if (op == "^") {
        return left ^ right;
      }
      if (op == "&") {
        return left & right;
      }
      if (op == "+") {
        return left + right;
      }
      if (minus(op)) {
        return left - right;
      }
      if (op == "*" || op == "×") {
        return left * right;
      }
      if (op == "<<" || op == ">>") {
        if (right >= format.bits) {
          return std::unexpected(Problem{Shift});
        }
        if (op == "<<") {
          return left << right;
        }
        if (format.negative(left)) {
          return ~((~left & format.mask()) >> right);
        }
        return left >> right;
      }
      if (right == 0) {
        return std::unexpected(Problem{DivisionByZero});
      }
      // Work on magnitudes so even INT64_MIN / -1 has defined wraparound.
      const bool negativeLeft = format.negative(left), negativeRight = format.negative(right);
      if (negativeLeft) {
        left = -left & format.mask();
      }
      if (negativeRight) {
        right = -right & format.mask();
      }
      if (op == "%") {
        return negativeLeft ? -(left % right) : left % right;
      }
      return negativeLeft != negativeRight ? -(left / right) : left / right;
    }

    class Parser {
    public:
      Parser(std::string_view text, Format format, Integer answer)
          : m_rest(text), m_token(next(m_rest)), m_format(format), m_answer(std::move(answer)) {}

      Integer run() {
        auto result = expression(1, 0);
        if (result && !m_token.empty()) {
          return std::unexpected(Problem{Invalid});
        }
        return result;
      }

    private:
      std::string_view take() { return std::exchange(m_token, next(m_rest)); }

      Integer operand(unsigned depth) {
        if (depth > 128) {
          return std::unexpected(Problem{TooLong});
        }
        const auto token = take();
        if (token.empty() || token == ")") {
          return std::unexpected(Problem{MissingValue});
        }
        if (token == "(") {
          auto value = expression(1, depth + 1);
          if (!value) {
            return value;
          }
          if (take() != ")") {
            return std::unexpected(Problem{Parentheses});
          }
          return value;
        }
        if (token == "Ans") {
          return m_answer;
        }
        if (minus(token) || token == "~" || token == "+") {
          if (minus(token) && !m_token.empty() && std::isdigit(static_cast<unsigned char>(m_token.front()))) {
            return literal(take(), m_format, true);
          }
          auto value = operand(depth + 1);
          if (!value || token == "+") {
            return value;
          }
          return (minus(token) ? -*value : ~*value) & m_format.mask();
        }
        return literal(token, m_format, false);
      }

      Integer expression(int minimum, unsigned depth) {
        auto left = operand(depth);
        while (left && precedence(m_token) >= minimum) {
          const auto op = take();
          auto right = expression(precedence(op) + 1, depth);
          if (!right) {
            return right;
          }
          left = apply(*left, op, *right, m_format);
          if (left) {
            *left &= m_format.mask();
          }
        }
        return left;
      }

      std::string_view m_rest;
      std::string_view m_token;
      Format m_format;
      Integer m_answer;
    };
  } // namespace

  std::string Format::print(Word value) const {
    if (base == 10 && negative(value)) {
      return "−" + std::to_string(-value & mask());
    }
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, base);
    std::string text(buffer, result.ptr);
    std::ranges::transform(text, text.begin(), [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    return text;
  }

  Integer decimal(std::string_view text, Format format) {
    format.base = 10;
    const bool negative = text.starts_with('-') || text.starts_with("−");
    if (negative) {
      text.remove_prefix(text.starts_with('-') ? 1 : std::string_view("−").size());
    }
    if (text.empty() || text.find_first_not_of("0123456789") != text.npos) {
      return std::unexpected(Problem{NonInteger});
    }
    return literal(text, format, negative);
  }

  bool validInput(std::string_view text, int base) {
    const auto allowed = digits.substr(0, static_cast<std::size_t>(base));
    while (!text.empty()) {
      const auto token = next(text);
      if (std::ranges::contains(symbols, token)) {
        continue;
      }
      for (char ch : token) {
        if (!allowed.contains(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))))) {
          return false;
        }
      }
    }
    return true;
  }

  std::expected<std::string, Problem> convert(std::string_view text, Format from, Format to) {
    std::string result;
    bool operand = true;
    while (!text.empty()) {
      const auto before = text;
      auto token = next(text);
      result += before.substr(0, before.size() - token.size() - text.size());
      if (token.empty()) {
        break;
      }
      bool sign = false;
      if (operand && minus(token) && from.base == 10 && from.isSigned) {
        auto rest = text;
        const auto number = next(rest);
        if (!number.empty() && std::isdigit(static_cast<unsigned char>(number.front()))) {
          sign = true;
          token = number;
          text = rest;
        }
      }
      if (std::ranges::contains(symbols, token)) {
        result += token;
        operand = token != ")" && token != "Ans";
      } else {
        auto number = literal(token, from, sign);
        if (!number) {
          return std::unexpected(number.error());
        }
        result += to.print(*number);
        operand = false;
      }
      if (result.size() > 4096) {
        return std::unexpected(Problem{TooLong});
      }
    }
    return result;
  }

  Integer evaluate(std::string_view text, Format format, Integer answer) {
    return Parser(text, format, std::move(answer)).run();
  }
} // namespace calc::programmer
