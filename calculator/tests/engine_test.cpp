#include "engine.h"
#include "tests/test_check.h"

int main() {
  calc::Engine engine;
  using enum calc::Angle;
  auto check = [&](const std::string& input, const std::string& expected, calc::Angle angle = Degrees) {
    const auto answer = engine.evaluate(input, angle);
    TEST_CHECK(answer && answer->text == expected);
  };
  check("1" + engine.decimalPoint() + "25 × (6 − 2)", "5");
  check("6*7(0)", "0");
  check("6*7(10)", "420");
  check("200 + 10%", "220");
  check("10000000000000000 + 1", "10000000000000001");
  auto third = engine.evaluate("1 ÷ 3");
  TEST_CHECK(third && third->approximate);
  engine.accept();
  check("7 + 4", "11");
  check("Ans × 3", "1");
  const auto chained = std::make_shared<calc::DraftId>();
  const auto original = engine.evaluate("Ans × 3", Degrees, chained);
  TEST_CHECK(original && original->text == "1");
  engine.accept();
  check("Ans × 3", "3");
  const auto restored = engine.evaluate("Ans × 3", Degrees, chained);
  TEST_CHECK(restored && restored->text == original->text);
  for (const auto& expression : {"1/0", "(4+2", "1) + (2", " ", "save(5, Ans)"}) {
    TEST_CHECK(!engine.evaluate(expression));
    engine.accept();
    check("Ans", "1");
  }
  for (const auto& expression : {"5+", "42 ÷  ", "sin( )", "2×()", "cos(3− )", "2^"}) {
    const auto answer = engine.evaluate(expression);
    TEST_CHECK(!answer && answer.error().kind == calc::Problem::Kind::MissingValue);
  }
  const auto unclosed = engine.evaluate("(4+");
  TEST_CHECK(!unclosed && unclosed.error().kind == calc::Problem::Kind::Parentheses);
  engine.accept();
  check("Ans", "1");
  check("sin(30)", "0" + engine.decimalPoint() + "5");
  check("sin(π÷2)", "1", Radians);
  check("asin(1)", "90", Degrees);
  check("atan(1)+acos(0)", "135");
  TEST_CHECK(!engine.evaluate("tan(90)", Degrees));
  TEST_CHECK(!engine.evaluate("tan(π÷2)", Radians));
  check("log10(100)+ln(e)+log2(8)", "6");
  check("cbrt(−27)+sqrt(81)+2^3", "14");
  check("abs(−4)+5!", "124");
  check("2^−3", "0" + engine.decimalPoint() + "125");
  check("(4²)²", "256");
  check("3÷(1÷(2))", "6");
  TEST_CHECK(!engine.evaluate(std::string(5000, '9')));
  TEST_CHECK(!engine.evaluate(std::string(150, '(') + "0" + std::string(150, ')')));
  check("sqrt(144)", "12");

  using enum calc::MemoryAction;
  auto saved = engine.updateMemory(Store);
  TEST_CHECK(saved && saved->text == "12");
  check("3", "3");
  auto added = engine.updateMemory(Add);
  TEST_CHECK(added && added->text == "15");
  auto subtracted = engine.updateMemory(Subtract);
  TEST_CHECK(subtracted && subtracted->text == "12");
  check("Ans", "1");
  TEST_CHECK(engine.updateMemory(Clear));
  TEST_CHECK(engine.updateMemory(Subtract)->text == "−1");
  TEST_CHECK(!engine.evaluate("1/0"));
  TEST_CHECK(!engine.updateMemory(Store));
  check("1", "1");
  TEST_CHECK(engine.updateMemory(Add)->text == "0");

  TEST_CHECK(engine.evaluate("1/3"));
  engine.accept();
  auto fraction = engine.updateMemory(Store);
  TEST_CHECK(fraction && fraction->approximate);
  check("(" + fraction->recall + ") × 3", "1");
  check("Ans × 3", "1");

  TEST_CHECK(engine.evaluate("π"));
  engine.accept();
  const auto radians = std::make_shared<calc::DraftId>();
  const auto unconfirmed = std::make_shared<calc::DraftId>();
  const auto preview = engine.evaluate("Ans", Degrees, unconfirmed);
  TEST_CHECK(preview);
  const auto square = engine.evaluate("ans^2", Radians, radians);
  TEST_CHECK(square);
  engine.accept();
  const auto again = engine.evaluate("ans^2", Radians, radians);
  TEST_CHECK(again && again->text == square->text);
  const auto live = engine.evaluate("Ans", Degrees, unconfirmed);
  TEST_CHECK(live && live->text == square->text);
  const auto fresh = engine.evaluate("ans^2", Radians);
  TEST_CHECK(fresh && fresh->text != square->text);
}
