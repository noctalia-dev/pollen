#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace calc::programmer {
  using Word = std::uint64_t;
  inline constexpr std::array widths{8U, 16U, 32U, 64U};
  struct Base {
    int value;
    std::string_view label;
  };
  inline constexpr std::array bases{Base{16, "HEX"}, Base{10, "DEC"}, Base{8, "OCT"}, Base{2, "BIN"}};

  constexpr std::string_view name(int base) {
    for (const auto& option : bases) {
      if (option.value == base) {
        return option.label;
      }
    }
    return {};
  }

  struct Format {
    int base = 10;
    unsigned bits = 64;
    bool isSigned = true;

    bool operator==(const Format&) const = default;
    Word mask() const { return UINT64_MAX >> (64 - bits); }
    bool negative(Word value) const { return isSigned && value > (mask() >> 1); }
    std::string print(Word value) const;
  };
} // namespace calc::programmer
