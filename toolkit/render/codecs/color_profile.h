#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Internal to the image codecs.
namespace codecs {

  // Larger profiles are ignored. Matches the metadata limit Wuffs applies to PNG.
  inline constexpr std::size_t kMaxIccProfileBytes = (std::size_t{1} << 24U) - 1U;

  // Reassembles the ICC profile a JPEG splits over its APP2 segments; empty when absent or incomplete.
  std::vector<std::uint8_t> jpegIccProfile(std::span<const std::uint8_t> data);

  // Converts straight-alpha RGBA8 from the embedded profile's colors to sRGB in place. Unreadable and non-RGB
  // profiles leave the pixels alone: grayscale and CMYK sources were already expanded to RGB by their decoder.
  void convertToSrgb(std::vector<std::uint8_t>& rgba, std::span<const std::uint8_t> iccProfile);

} // namespace codecs
