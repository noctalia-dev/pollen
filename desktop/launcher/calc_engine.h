#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

// The libqalculate side of the launcher calculator. It lives in libpollen-calc.so, which MathProvider loads on the
// first calculation and unloads when the launcher closes, so a session that is not calculating does not pay for
// libqalculate's code, relocations and global state. Both sides are built together, so the interface is plain C++.
class CalcEngine {
public:
  virtual ~CalcEngine() = default;

  // The printed result of a trimmed expression, or nullopt on an error or a no-op such as a bare number.
  virtual std::optional<std::string> evaluate(const std::string& expression) = 0;

  // Whether libqalculate can download exchange rates, and the (url, file) pairs to refresh.
  virtual bool canFetchExchangeRates() = 0;
  virtual std::vector<std::pair<std::string, std::string>> exchangeRateSources() = 0;
  // Reload exchange rates after the files were updated.
  virtual void reloadExchangeRates() = 0;
};

// Exported by libpollen-calc.so: a Calculator loaded with exchange rates, global and user definitions, with the
// functions that run programs or touch files disabled.
extern "C" CalcEngine* pollen_calc_engine_create();
