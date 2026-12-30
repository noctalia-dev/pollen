#include "engine.h"
#include "tests/test_check.h"

int main() {
  calc::Engine engine;
  auto check = [&](const std::string& input, const std::string& expected) {
    const auto answer = engine.evaluate(input);
    TEST_CHECK(answer && answer->text == expected);
  };
  check("1" + engine.decimalPoint() + "25 × (6 − 2)", "5");
  check("200 + 10%", "220");
  check("10000000000000000 + 1", "10000000000000001");
  auto third = engine.evaluate("1 ÷ 3");
  TEST_CHECK(third && third->approximate);
  engine.accept();
  check("7 + 4", "11");
  check("Ans × 3", "1");
  engine.accept();
  for (const auto& expression : {"1/0", "5+", "(4+2", "1) + (2", "()", " ", "save(5, Ans)"}) {
    TEST_CHECK(!engine.evaluate(expression));
    engine.accept();
    check("Ans", "1");
  }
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
}
