#pragma once

#include <array>
#include <string_view>

namespace calc {
  struct ScientificKey {
    std::string_view label;
    std::string_view input;
    std::string_view tooltip;
  };

  struct KeyPair {
    ScientificKey first;
    ScientificKey second{};
    int wideCell;
  };

  // The compact grid reads across five columns. Keep related functions on the same
  // row when the grid moves alongside the number pad and has three columns.
  inline constexpr std::array<KeyPair, 15> scientificKeys{{
      {{"2nd", "2nd", "calculator.second"}, {}, 0},
      {{"sin", "sin(", "calculator.sin"}, {"sin⁻¹", "asin(", "calculator.asin"}, 3},
      {{"cos", "cos(", "calculator.cos"}, {"cos⁻¹", "acos(", "calculator.acos"}, 4},
      {{"tan", "tan(", "calculator.tan"}, {"tan⁻¹", "atan(", "calculator.atan"}, 5},
      {{"π", "π", "calculator.pi"}, {}, 1},
      {{"x²", "²", "calculator.square"}, {"x³", "³", "calculator.cube"}, 6},
      {{"√x", "sqrt(", "calculator.sqrt"}, {"∛x", "cbrt(", "calculator.cbrt"}, 7},
      {{"xʸ", "^", "calculator.power"}, {}, 8},
      {{"log₁₀", "log10(", "calculator.log10"}, {"log₂", "log2(", "calculator.log2"}, 9},
      {{"ln", "ln(", "calculator.ln"}, {}, 10},
      {{"x!", "!", "calculator.factorial"}, {}, 12},
      {{"1/x", "1÷(", "calculator.reciprocal"}, {}, 13},
      {{"|x|", "abs(", "calculator.abs"}, {}, 14},
      {{"eˣ", "exp(", "calculator.exp"}, {"10ˣ", "10^(", "calculator.exp10"}, 11},
      {{"e", "e", "calculator.euler"}, {}, 2},
  }};
} // namespace calc
