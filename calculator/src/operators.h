#pragma once

#include <algorithm>
#include <string_view>

namespace calc {
  inline constexpr std::string_view operators[] = {"+", "−", "×", "÷", "-", "*", "/", "∕", "^"};
  inline constexpr std::string_view integerOperators[] = {"+", "−", "×", "÷", "-", "*",  "/",
                                                          "∕", "^", "&", "|", "%", "<<", ">>"};
  inline bool isOperation(std::string_view key) { return std::ranges::contains(operators, key); }
} // namespace calc
