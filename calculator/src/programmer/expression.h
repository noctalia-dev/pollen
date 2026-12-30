#pragma once

#include "engine.h"

namespace calc::programmer {
  using Integer = std::expected<Word, Problem>;
  Integer decimal(std::string_view text, Format format);
  Integer evaluate(std::string_view text, Format format, Integer answer);
  std::expected<std::string, Problem> convert(std::string_view text, Format from, Format to);
  bool validInput(std::string_view text, int base);
} // namespace calc::programmer
