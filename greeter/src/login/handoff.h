#pragma once

#include <cstdio>

namespace greeter {
  struct Appearance;
  bool writeHandoff(const Appearance& appearance, std::FILE* output);
} // namespace greeter
