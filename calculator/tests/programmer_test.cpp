#include "programmer/expression.h"
#include "tests/test_check.h"

#include <iostream>

int main() {
  using namespace calc;
  using namespace calc::programmer;
  Engine engine;
  constexpr Format signed8{10, 8}, unsigned8{10, 8, false}, hex{16, 8}, binary{2, 8};
  auto check = [&](Format format, const std::string& input, const std::string& expected) {
    auto result = engine.evaluate(input, format);
    if (!result || result->text != expected) {
      std::cerr << input << " expected " << expected << " got " << (result ? result->text : "error") << std::endl;
    }
    TEST_CHECK(result && result->text == expected);
  };
  check(signed8, "127+1", "−128");
  check(signed8, "−128/-1", "−128");
  check(signed8, "−7÷3", "−2");
  check(signed8, "−7%3", "−1");
  check(unsigned8, "(255+1)/2", "0");
  check(unsigned8, "1−2", "255");
  check(signed8, "64×2>>1", "−64");
  check(unsigned8, "128 >> 1", "64");
  check(hex, "(f0 & a5) | 3", "A3");
  check(hex, "ff ^ 33", "CC");
  check(hex, "~f0", "F");
  check(hex, "ab << 1", "56");
  check(binary, "11 + 1 << 10", "10000");
  check({8, 16}, "77 + 1", "100");
  check(signed8, "~−1", "0");
  check(signed8, "1 | 2 ^ 3 & 4", "3");
  check({}, "−9223372036854775808 ÷ −1", "−9223372036854775808");
  check({}, "-9223372036854775808 >> 63", "−1");
  check({10, 64, false}, "18446744073709551615+1", "0");
  check({16, 64, false}, "FFFFFFFFFFFFFFFF", "FFFFFFFFFFFFFFFF");
  engine.accept();
  check({16, 64, false}, "Ans >> 3", "1FFFFFFFFFFFFFFF");
  const auto largest = engine.evaluate("Ans");
  TEST_CHECK(largest && largest->text == "18446744073709551615");
  check(hex, "FF", "FF");
  engine.accept();
  const auto incremented = engine.evaluate("Ans+1");
  TEST_CHECK(incremented && incremented->text == "0");
  check(hex, "Ans−1", "FE");
  const auto memory = engine.updateMemory(MemoryAction::Store);
  TEST_CHECK(memory && memory->text == "−2");
  check(hex, "3", "3");
  engine.accept();
  const auto chained = engine.evaluate("Ans+1", hex);
  TEST_CHECK(chained && chained->text == "4");
  engine.accept();
  TEST_CHECK(chained->usedAns == 3);
  check({16, 8, false}, hex.print(*chained->usedAns) + "+1", "4");
  check(hex, "Ans+1", "5");
  TEST_CHECK(engine.evaluate("1/3"));
  engine.accept();
  TEST_CHECK(!engine.evaluate("Ans", signed8));
  for (const auto* text : {"2<<", "8%", "5 & (2 | )", "~"}) {
    const auto result = engine.evaluate(text, signed8);
    TEST_CHECK(!result && result.error().kind == Problem::Kind::MissingValue);
  }
  for (const auto& text : {"128", "-129", "1<<8", "1>>-1", "12/0", "1%0", "2*", "3.5", "2 4", "A", "1<3", "()", "~"}) {
    TEST_CHECK(!engine.evaluate(text, signed8));
  }
  TEST_CHECK(!engine.evaluate(std::string(500, '~') + "1", unsigned8));
  TEST_CHECK(!engine.evaluate("100", hex));
  TEST_CHECK(!engine.evaluate("18446744073709551616", Format{10, 64, false}));
  TEST_CHECK(validInput("Ans + ff ^ AA", 16));
  TEST_CHECK(!validInput("1 + 102", 2));
  TEST_CHECK(!validInput("8", 8));
  TEST_CHECK(!validInput("sin(1)", 16));
  TEST_CHECK(convert("−128 + (10 << 1)", signed8, hex) == "80 + (A << 1)");
  TEST_CHECK(convert("- 128 - 1", signed8, hex) == "80 - 1");
  TEST_CHECK(convert("FF−A+Ans", hex, signed8) == "−1−10+Ans");
  TEST_CHECK(convert("10+", signed8, binary) == "1010+");
  TEST_CHECK(convert("−1", signed8, unsigned8) == "255");
  TEST_CHECK(!convert("256", unsigned8, hex));
}
