#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace calc::programmer {
  using Word = std::uint64_t;
  inline constexpr std::array widths{8U, 16U, 32U, 64U};
  inline constexpr std::array bases{16, 10, 8, 2};

  constexpr std::string_view name(int base) {
    switch (base) {
    case 16:
      return "HEX";
    case 10:
      return "DEC";
    case 8:
      return "OCT";
    case 2:
      return "BIN";
    default:
      return {};
    }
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
