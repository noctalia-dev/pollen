#include "basic_input.h"
#include "tests/test_check.h"

int main() {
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
  TEST_CHECK(calc::acceptsBasicText("(Ans + 1.5) ÷ −2 × 100%", "."));
  TEST_CHECK(calc::acceptsBasicText("1,5 * (2,25 - 1) / 2", ","));
  for (const auto* input : {"1.2.3", "1_2", "5×−_asd", "As", "Anss", "sqrt(9)", "12 kg", "1\n2", "1,23"}) {
    TEST_CHECK(!calc::acceptsBasicText(input, "."));
  }
}
