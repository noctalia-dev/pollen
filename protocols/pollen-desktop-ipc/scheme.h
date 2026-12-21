#pragma once

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace pollen::desktop::theme {
  enum class Scheme {
    TonalSpot,
    Content,
    FruitSalad,
    Rainbow,
    Monochrome,
    Vibrant,
    Faithful,
    Soft,
    Dysfunctional,
    Muted,
  };

  inline constexpr auto kSchemeEntries = std::to_array<std::pair<std::string_view, Scheme>>({
      {"m3-tonal-spot", Scheme::TonalSpot},
      {"m3-content", Scheme::Content},
      {"m3-fruit-salad", Scheme::FruitSalad},
      {"m3-rainbow", Scheme::Rainbow},
      {"m3-monochrome", Scheme::Monochrome},
      {"vibrant", Scheme::Vibrant},
      {"faithful", Scheme::Faithful},
      {"soft", Scheme::Soft},
      {"dysfunctional", Scheme::Dysfunctional},
      {"muted", Scheme::Muted},
  });

  inline constexpr std::array<std::string_view, kSchemeEntries.size()> kSchemeNames = [] {
    std::array<std::string_view, kSchemeEntries.size()> names{};
    for (std::size_t i = 0; i < kSchemeEntries.size(); ++i) {
      names[i] = kSchemeEntries[i].first;
    }
    return names;
  }();

  inline constexpr auto kDefaultSchemeIndex =
      std::ranges::find(kSchemeEntries, Scheme::Content, &decltype(kSchemeEntries)::value_type::second)
      - kSchemeEntries.begin();
  inline constexpr auto kDefaultSchemeName = kSchemeNames[kDefaultSchemeIndex];
} // namespace pollen::desktop::theme
