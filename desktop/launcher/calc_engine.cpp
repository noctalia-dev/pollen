#include "launcher/calc_engine.h"

#include <libqalculate/BuiltinFunctions.h>
#include <libqalculate/Calculator.h>
#include <libqalculate/Function.h>
#include <memory>

namespace {

  class QalculateEngine final : public CalcEngine {
  public:
    QalculateEngine() : m_calc(std::make_unique<Calculator>()) {
#if QALCULATE_MAJOR_VERSION == 5 && QALCULATE_MINOR_VERSION == 10 && QALCULATE_MICRO_VERSION == 0
      // 5.10.0 always clears GMP state on destruction and leaves its initialized flag set (Qalculate/libqalculate#951).
      // Use the library's exported initializer for each instance, including rebuilds after a definitions change.
      extern void init_randstate();
      init_randstate();
#endif
      // Load any cached rates before definitions so currency units pick them up.
      m_calc->loadExchangeRates();
      m_calc->loadGlobalDefinitions();
      m_calc->loadLocalDefinitions();
      // These run programs or touch files, so a pasted expression could execute code while it is typed.
      // Must run after loadLocalDefinitions(), which re-activates any inactive non-local function.
      for (const int id : {FUNCTION_ID_COMMAND, FUNCTION_ID_PLOT, FUNCTION_ID_LOAD, FUNCTION_ID_EXPORT}) {
        if (MathFunction* function = m_calc->getFunctionById(id); function != nullptr) {
          function->setActive(false);
        }
      }
    }

    std::optional<std::string> evaluate(const std::string& expression) override {
      // Drop any messages left over from a previous evaluation.
      m_calc->clearMessages();

      EvaluationOptions eo = default_user_evaluation_options;
      eo.parse_options.dot_as_separator = m_calc->default_dot_as_separator;
      PrintOptions po = default_print_options;
      po.use_unicode_signs = false;
      // Collapse interval arithmetic to a single rounded value instead of "interval(a, b)".
      po.interval_display = INTERVAL_DISPLAY_SIGNIFICANT_DIGITS;

      // libqalculate expects '.' decimals internally; convert locale signs first.
      const std::string input = m_calc->unlocalizeExpression(expression, eo.parse_options);
      if (input.empty()) {
        return std::nullopt;
      }

      std::string output = m_calc->calculateAndPrint(input, /*msecs=*/200, eo, po);

      bool hadError = false;
      for (CalculatorMessage* m = m_calc->message(); m != nullptr; m = m_calc->nextMessage()) {
        if (m->type() == MESSAGE_ERROR) {
          hadError = true;
        }
      }

      // Reject errors and no-ops (e.g. the user just typed a bare number).
      if (hadError || output.empty() || output == input || output == expression) {
        return std::nullopt;
      }
      return output;
    }

    bool canFetchExchangeRates() override { return m_calc->canFetch(); }

    std::vector<std::pair<std::string, std::string>> exchangeRateSources() override {
      std::vector<std::pair<std::string, std::string>> sources;
      for (int i = 1;; ++i) {
        std::string url = m_calc->getExchangeRatesUrl(i);
        std::string file = m_calc->getExchangeRatesFileName(i);
        if (url.empty() || file.empty()) {
          return sources;
        }
        sources.emplace_back(std::move(url), std::move(file));
      }
    }

    void reloadExchangeRates() override { m_calc->loadExchangeRates(); }

  private:
    // Calculator::reset() leaves lazily cached items (e.g. the radian unit) dangling, so every rebuild is a new engine.
    std::unique_ptr<Calculator> m_calc;
  };

} // namespace

extern "C" CalcEngine* pollen_calc_engine_create() { return new QalculateEngine(); }
