#pragma once

#include "theme/palette.h"

#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>

namespace pollen::desktop::theme {

  std::optional<GeneratedPalette> parseGeneratedPalette(const nlohmann::json& doc);
  enum class Scheme;
  enum class Variant { Dark, Light, Both };

  // Serialize a GeneratedPalette to JSON. Values are "#rrggbb" strings emitted
  // in the canonical iteration order from tokens.h. `Both` wraps dark+light in
  // `{"dark": {...}, "light": {...}}`; `Dark`/`Light` emit a flat token map.
  std::string toJson(const GeneratedPalette& palette, Scheme scheme, Variant variant);

} // namespace pollen::desktop::theme
