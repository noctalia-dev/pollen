#include "scientific/input.h"
#include "tests/test_check.h"

int main() {
  auto basic = [](std::string_view text, std::string_view decimal) {
    return calc::inputType(text, decimal) == calc::InputType::Basic;
  };
  auto edit = [](std::string text, std::string_view key, std::size_t selected = 0) {
    const auto cursor = text.find('|');
    TEST_CHECK(cursor != std::string::npos);
    text.erase(cursor, 1);
    if (const auto range = calc::keypadRange(text, {cursor, cursor + selected}, key, ".")) {
      text.replace(range->start, range->end - range->start, key);
    }
    return text;
  };
  TEST_CHECK(edit("8+|", "×") == "8×");
  TEST_CHECK(edit("8×|", "×") == "8×");
  TEST_CHECK(edit("8÷|2", "+") == "8+2");
  TEST_CHECK(edit("8|−2", "÷") == "8÷2");
  TEST_CHECK(edit("8|+2", "×", 1) == "8×2");
  TEST_CHECK(edit("8 * |2", "÷") == "8 ÷2");
  TEST_CHECK(edit("|", "+").empty());
  TEST_CHECK(edit("|", "−") == "−");
  TEST_CHECK(edit("(−|", "−") == "(−");
  TEST_CHECK(edit("5×|", "−") == "5×−");
  TEST_CHECK(edit("5/−|", "−") == "5/−");
  TEST_CHECK(edit("5×−|", "+") == "5+");
  TEST_CHECK(edit("2^|", "−") == "2^−");
  TEST_CHECK(edit("2^−|", "+") == "2+");
  TEST_CHECK(edit("2^|", "^") == "2^");
  TEST_CHECK(edit("2|^3", "×") == "2×3");
  TEST_CHECK(edit("5−|", "×") == "5×");
  TEST_CHECK(edit("50%|", "%") == "50%");
  TEST_CHECK(edit("50%|", "+") == "50%+");
  TEST_CHECK(edit("200+|", "%") == "200+");
  TEST_CHECK(edit("200+10|", "%") == "200+10%");
  TEST_CHECK(edit("1.2|", ".") == "1.2");
  TEST_CHECK(edit("1|2.3", ".") == "12.3");
  TEST_CHECK(edit("1.2+3|", ".") == "1.2+3.");
  TEST_CHECK(edit("1|.2", ".", 1) == "1.2");
  TEST_CHECK(!calc::keypadRange("1,2", {3, 3}, ".", ","));
  TEST_CHECK(basic("(Ans + 1.5) ÷ −2 × 100%", "."));
  TEST_CHECK(basic("1,5 * (2,25 - 1) / 2", ","));
  for (const auto* input : {"1.2.3", "1_2", "5×−_asd", "As", "Anss", "sqrt(9)", "12 kg", "1\n2", "1,23"}) {
    TEST_CHECK(!basic(input, "."));
  }
  for (const auto* input : {"sqrt(9)", "sin(π/2)", "asin(sin(30))", "log10(10)+log2(2)", "2^−3", "4!+π²", "1E-3"}) {
    TEST_CHECK(calc::inputType(input, ".") == calc::InputType::Scientific);
  }
  TEST_CHECK(calc::inputType("cos(1,5)", ",") == calc::InputType::Scientific);
  for (const auto* input : {"save(1)", "sqrt(9)+garbage", "log20(2)", "0xFF", "2 kg", "sin(1.2.3)"}) {
    TEST_CHECK(calc::inputType(input, ".") == calc::InputType::Invalid);
  }
  auto operand = [](std::string_view text) {
    const auto [start, end] = calc::operandRange(text, {text.size(), text.size()});
    return text.substr(start, end - start);
  };
  TEST_CHECK(operand("3+asin(sin(30))") == "asin(sin(30))");
  TEST_CHECK(operand("2×log10(100)²") == "log10(100)²");
  TEST_CHECK(operand("2×(3+4)") == "(3+4)");
  TEST_CHECK(operand("2×π") == "π");
  TEST_CHECK(operand("2−1,25") == "1,25");
  TEST_CHECK(operand("7+1.25E−4") == "1.25E−4");
  TEST_CHECK(operand("e+2") == "2");
  TEST_CHECK(operand("Ans÷").empty());
  TEST_CHECK(calc::postfix("4²", "²", false) == "(4²)²");
  TEST_CHECK(calc::postfix("2+1", "!", true) == "(2+1)!");
}
