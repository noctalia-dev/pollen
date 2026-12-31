#pragma once

#include "programmer/format.h"

#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>

class Calculator;
class KnownVariable;
class MathStructure;

namespace calc {
  // Only the identity crosses threads. The unrounded operand stays in Engine.
  struct DraftId {};
  using DraftRef = std::shared_ptr<const DraftId>;

  struct Answer {
    std::string text;
    bool approximate;
    std::string recall;
    std::optional<programmer::Word> usedAns;
  };
  enum class MemoryAction { Store, Add, Subtract, Clear };
  enum class Angle { Degrees, Radians };
  struct Problem {
    enum class Kind {
      Parentheses,
      MissingValue,
      Invalid,
      Timeout,
      TooLong,
      NonInteger,
      Overflow,
      DivisionByZero,
      Shift
    };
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

    Result evaluate(const std::string& expression, Evaluation mode = Angle::Degrees, const DraftRef& draft = {});
    void accept();
    Result updateMemory(MemoryAction action);
    std::string decimalPoint() const;

  private:
    Result format(const MathStructure& value);
    std::unique_ptr<Calculator> m_calculator;
    KnownVariable* m_variable;
    std::shared_ptr<const MathStructure> m_answer;
    std::map<std::weak_ptr<const DraftId>, std::shared_ptr<const MathStructure>, std::owner_less<>> m_operands;
    std::weak_ptr<const DraftId> m_previewDraft;
    std::unique_ptr<MathStructure> m_preview;
    std::unique_ptr<MathStructure> m_memory;
  };
} // namespace calc
