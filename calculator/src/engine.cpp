#include "engine.h"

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
    m_answer = new KnownVariable("", "Ans", MathStructure(0));
    m_calculator->addVariable(m_answer);
  }

  Engine::~Engine() = default;

  std::string Engine::decimalPoint() const { return m_calculator->getDecimalPoint(); }

  Result Engine::evaluate(const std::string& expression) {
    m_preview.reset();
    if (expression.size() > 4096) {
      return std::unexpected(Problem{Problem::Kind::TooLong});
    }
    if (expression.find_first_not_of(" \t\r\n") == std::string::npos) {
      return std::unexpected(Problem{Problem::Kind::Invalid});
    }
    // The parser silently balances parentheses. Do not commit the repaired expression.
    int depth = 0;
    for (char c : expression) {
      if (c == '(') {
        if (++depth > 128) {
          return std::unexpected(Problem{Problem::Kind::TooLong});
        }
      } else if (c == ')' && --depth < 0) {
        return std::unexpected(Problem{Problem::Kind::Parentheses});
      }
    }
    if (depth != 0) {
      return std::unexpected(Problem{Problem::Kind::Parentheses});
    }

    auto& calculator = *m_calculator;
    calculator.clearMessages();
    auto options = default_user_evaluation_options;
    options.parse_options.unknowns_enabled = false;
    options.parse_options.dot_as_separator = calculator.default_dot_as_separator;
    const auto input = calculator.unlocalizeExpression(expression, options.parse_options);
    auto value = std::make_unique<MathStructure>();
    if (!calculator.calculate(value.get(), input, 750, options) || value->isAborted()) {
      return std::unexpected(Problem{Problem::Kind::Timeout});
    }
    bool approximate = false;
    auto format = default_print_options;
    format.use_unicode_signs = true;
    format.is_approximate = &approximate;
    format.interval_display = INTERVAL_DISPLAY_SIGNIFICANT_DIGITS;
    auto text = calculator.print(*value, 500, format);
    if (calculator.aborted()) {
      return std::unexpected(Problem{Problem::Kind::Timeout});
    }
    // Division by zero and ignored trailing operators are warnings, even with a printable value.
    for (auto* message = calculator.message(); message; message = calculator.nextMessage()) {
      if (message->type() != MESSAGE_INFORMATION) {
        return std::unexpected(Problem{Problem::Kind::Invalid, message->message()});
      }
    }
    if (value->isUndefined() || text.empty()) {
      return std::unexpected(Problem{Problem::Kind::Invalid});
    }
    if (text.size() > 4096) {
      return std::unexpected(Problem{Problem::Kind::TooLong});
    }
    m_preview = std::move(value);
    return Answer{std::move(text), approximate};
  }

  void Engine::accept() {
    // Use the unrounded value, including exact fractions (calculator-engine).
    if (m_preview) {
      m_answer->set(*m_preview);
      m_preview.reset();
    }
  }
} // namespace calc
