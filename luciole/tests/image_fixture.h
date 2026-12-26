#pragma once

#include "render/codecs/image_encoder.h"
#include "tests/test_check.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

// Single-color images; `color` is 0xRRGGBBAA.
inline std::vector<std::uint8_t> solidRgba(int width, int height, std::uint32_t color) {
  std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U);
  for (std::size_t i = 0; i < rgba.size(); ++i) {
    rgba[i] = static_cast<std::uint8_t>(color >> (24U - 8U * (i % 4U)));
  }
  return rgba;
}

inline std::vector<std::uint8_t> solidJpeg(int width, int height, std::uint32_t color) {
  auto bytes = encodeJpeg(solidRgba(width, height, color).data(), width, height, 100);
  TEST_CHECK(!bytes.empty());
  return bytes;
}

inline void writeSolidPng(const std::filesystem::path& path, int width, int height, std::uint32_t color) {
  const auto bytes = encodePng(solidRgba(width, height, color).data(), width, height);
  TEST_CHECK(!bytes.empty());
  std::ofstream file(path, std::ios::binary);
  TEST_CHECK(
      file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())).flush()
  );
}
