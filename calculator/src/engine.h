#pragma once

#include "programmer/format.h"

#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <variant>

class Calculator;
class KnownVariable;
class MathStructure;

namespace calc {
  struct Answer {
    std::string text;
    bool approximate;
    std::string recall;
    std::optional<programmer::Word> usedAns;
  };
  enum class MemoryAction { Store, Add, Subtract, Clear };
  enum class Angle { Degrees, Radians };
  struct Problem {
    enum class Kind { Parentheses, Invalid, Timeout, TooLong, NonInteger, Overflow, DivisionByZero, Shift };
    Kind kind;
    std::string reason;
  };
  using Result = std::expected<Answer, Problem>;
  using Evaluation = std::variant<Angle, programmer::Format>;

  // libqalculate has a process-wide calculator. All its objects stay on one worker.
  class Engine {
  public:
    Engine();
    ~Engine();

    Result evaluate(const std::string& expression, Evaluation mode = Angle::Degrees);
    void accept();
    Result updateMemory(MemoryAction action);
    std::string decimalPoint() const;

  private:
    Result format(const MathStructure& value);
    std::unique_ptr<Calculator> m_calculator;
    KnownVariable* m_answer;
    std::unique_ptr<MathStructure> m_preview;
    std::unique_ptr<MathStructure> m_memory;
  };
} // namespace calc
