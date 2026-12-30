#pragma once

#include <expected>
#include <memory>
#include <string>

class Calculator;
class KnownVariable;
class MathStructure;

namespace calc {
  struct Answer {
    std::string text;
    bool approximate;
  };
  struct Problem {
    enum class Kind { Parentheses, Invalid, Timeout, TooLong };
    Kind kind;
    std::string reason;
  };
  using Result = std::expected<Answer, Problem>;

  // libqalculate has a process-wide calculator. All its objects stay on one worker.
  class Engine {
  public:
    Engine();
    ~Engine();

    Result evaluate(const std::string& expression);
    void accept();
    std::string decimalPoint() const;

  private:
    std::unique_ptr<Calculator> m_calculator;
    KnownVariable* m_answer;
    std::unique_ptr<MathStructure> m_preview;
  };
} // namespace calc
