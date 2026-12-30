#include "engine.h"

#include "expression/operators.h"
#include "programmer/expression.h"

#include <libqalculate/BuiltinFunctions.h>
#include <libqalculate/Calculator.h>
#include <libqalculate/Variable.h>

namespace calc {
  Engine::Engine() : m_calculator(std::make_unique<Calculator>()) {
    m_calculator->setPrecision(16);
    m_calculator->loadGlobalDefinitions();
    // Even pasted expressions are evaluated as the user types. No running programs,
    // reading or writing files, plotting, or defining variables during a preview.
    for (const int id :
         {FUNCTION_ID_COMMAND, FUNCTION_ID_LOAD, FUNCTION_ID_EXPORT, FUNCTION_ID_PLOT, FUNCTION_ID_SAVE}) {
      if (auto* function = m_calculator->getFunctionById(id)) {
        function->setActive(false);
      }
    }
    m_answer = std::make_shared<MathStructure>(0);
    m_variable = new KnownVariable("", "Ans", *m_answer);
    m_calculator->addVariable(m_variable);
  }

  Engine::~Engine() = default;

  std::string Engine::decimalPoint() const { return m_calculator->getDecimalPoint(); }

  Result Engine::evaluate(const std::string& expression, Evaluation mode, const DraftRef& draft) {
    m_preview.reset();
    m_previewDraft.reset();
    std::erase_if(m_operands, [](const auto& pair) { return pair.first.expired(); });
    if (expression.size() > 4096) {
      return std::unexpected(Problem{Problem::Kind::TooLong});
    }
    if (expression.find_first_not_of(" \t\r\n") == std::string::npos) {
      return std::unexpected(Problem{Problem::Kind::Invalid});
    }
    // libqalculate repairs incomplete expressions. Catch the common cases here
    // so the user gets a short diagnostic without matching translated warnings.
    int depth = 0;
    bool missingValue = false;
    const auto incomplete = [](std::string_view prefix) {
      prefix = prefix.substr(0, prefix.find_last_not_of(" \t\r\n") + 1);
      return prefix.ends_with('(')
          || std::ranges::any_of(operators, [prefix](auto op) { return prefix.ends_with(op); });
    };
    for (std::size_t i = 0; i < expression.size(); ++i) {
      const auto c = expression[i];
      if (c == '(') {
        if (++depth > 128) {
          return std::unexpected(Problem{Problem::Kind::TooLong});
        }
      } else if (c == ')') {
        if (--depth < 0) {
          return std::unexpected(Problem{Problem::Kind::Parentheses});
        }
        missingValue = missingValue || incomplete(std::string_view(expression).substr(0, i));
      }
    }
    if (depth != 0) {
      return std::unexpected(Problem{Problem::Kind::Parentheses});
    }
    if (missingValue || incomplete(expression)) {
      return std::unexpected(Problem{Problem::Kind::MissingValue});
    }

    auto& calculator = *m_calculator;
    calculator.clearMessages();
    if (const auto* format = std::get_if<programmer::Format>(&mode)) {
      programmer::Integer answer = std::unexpected(Problem{Problem::Kind::NonInteger});
      if (expression.contains("Ans")) {
        const auto& number = m_answer->number();
        if (number.isInteger()) {
          auto options = default_print_options;
          options.min_exp = EXP_NONE;
          if (number.integerLength() > 64) {
            answer = std::unexpected(Problem{Problem::Kind::Overflow});
          } else {
            answer = programmer::decimal(number.print(options), *format);
          }
        }
      }
      const auto result = programmer::evaluate(expression, *format, answer);
      if (!result) {
        return std::unexpected(result.error());
      }
      const auto decimal = programmer::Format{10, format->bits, format->isSigned}.print(*result);
      m_preview = std::make_unique<MathStructure>(
          Number(format->negative(*result) ? "-" + std::to_string(-*result & format->mask()) : decimal)
      );
      return Answer{format->print(*result), false, decimal, answer ? std::optional{*answer} : std::nullopt};
    }
    // Restoring an expression after Enter must use its original Ans, including
    // digits absent from the displayed value (calculator-engine).
    if (expression.contains("Ans") || expression.contains("ans")) {
      m_previewDraft = draft;
      const auto found = m_operands.find(draft);
      m_variable->set(found == m_operands.end() ? *m_answer : *found->second);
    }
    auto options = default_user_evaluation_options;
    options.parse_options.unknowns_enabled = false;
    options.parse_options.units_enabled = false;
    options.parse_options.angle_unit =
        std::get<Angle>(mode) == Angle::Degrees ? ANGLE_UNIT_DEGREES : ANGLE_UNIT_RADIANS;
    options.parse_options.dot_as_separator = calculator.default_dot_as_separator;
    const auto input = calculator.unlocalizeExpression(expression, options.parse_options);
    auto value = std::make_unique<MathStructure>();
    if (!calculator.calculate(value.get(), input, 750, options) || value->isAborted()) {
      return std::unexpected(Problem{Problem::Kind::Timeout});
    }
    auto answer = format(*value);
    if (answer) {
      m_preview = std::move(value);
    }
    return answer;
  }

  Result Engine::format(const MathStructure& value) {
    auto& calculator = *m_calculator;
    bool approximate = false;
    auto format = default_print_options;
    if (value.isNumber() && value.number().isInteger() && value.number().integerLength() <= 64) {
      format.min_exp = EXP_NONE;
    }
    format.use_unicode_signs = true;
    format.is_approximate = &approximate;
    format.interval_display = INTERVAL_DISPLAY_SIGNIFICANT_DIGITS;
    auto text = calculator.print(value, 500, format);
    if (calculator.aborted()) {
      return std::unexpected(Problem{Problem::Kind::Timeout});
    }
    // Keep repeating fractions editable without feeding a rounded decimal back to the parser.
    auto recall = text;
    if (approximate && value.isNumber() && value.number().isRational()) {
      format.is_approximate = nullptr;
      format.number_fraction_format = FRACTION_DECIMAL_EXACT;
      auto exact = calculator.print(value, 500, format);
      if (calculator.aborted()) {
        return std::unexpected(Problem{Problem::Kind::Timeout});
      }
      if (!exact.empty() && exact.size() <= 4096) {
        recall = std::move(exact);
      }
    }
    // Division by zero and ignored trailing operators are warnings, even with a printable value.
    for (auto* message = calculator.message(); message; message = calculator.nextMessage()) {
      if (message->type() != MESSAGE_INFORMATION) {
        return std::unexpected(Problem{Problem::Kind::Invalid, message->message()});
      }
    }
    // At a pole libqalculate may return the original function without a warning (calculator-engine).
    if (!value.isNumber() || text.empty()) {
      return std::unexpected(Problem{Problem::Kind::Invalid});
    }
    if (text.size() > 4096) {
      return std::unexpected(Problem{Problem::Kind::TooLong});
    }
    return Answer{std::move(text), approximate, std::move(recall)};
  }

  void Engine::accept() {
    // Use the unrounded value, including exact fractions (calculator-engine).
    if (m_preview) {
      if (!m_previewDraft.expired()) {
        m_operands.try_emplace(m_previewDraft, m_answer);
      }
      m_answer = std::make_shared<MathStructure>(*m_preview);
    }
  }

  Result Engine::updateMemory(MemoryAction action) {
    if (action == MemoryAction::Clear) {
      m_memory.reset();
      return Answer{};
    }
    if (!m_preview) {
      return std::unexpected(Problem{Problem::Kind::Invalid});
    }
    m_calculator->clearMessages();
    auto next = std::make_unique<MathStructure>(*m_preview);
    if (action != MemoryAction::Store) {
      if (m_memory) {
        next->set(*m_memory);
      } else {
        next->set(0);
      }
      if (action == MemoryAction::Add) {
        *next += *m_preview;
      } else {
        *next -= *m_preview;
      }
      if (!m_calculator->calculate(next.get(), 750) || next->isAborted()) {
        return std::unexpected(Problem{Problem::Kind::Timeout});
      }
    }
    auto result = format(*next);
    if (result) {
      m_memory = std::move(next);
    }
    return result;
  }
} // namespace calc
