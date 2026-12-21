#include "shell/bar/widgets/dock/icon_shadow.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace shell::dock {

  ToplevelIconPixels makeIconShadow(const ToplevelIconPixels& source, int size, int pad) {
    if (size <= 0 || pad <= 0 || !source.valid()) {
      return {};
    }
    const int width = size + pad * 2;
    const float sigma = static_cast<float>(pad) / 3.0F;
    const auto sourceWidth = static_cast<float>(source.width);
    const auto sourceHeight = static_cast<float>(source.height);
    const float scale = static_cast<float>(size) / std::max(sourceWidth, sourceHeight);
    const float left = (static_cast<float>(size) - sourceWidth * scale) * 0.5F;
    const float top = (static_cast<float>(size) - sourceHeight * scale) * 0.5F;
    const auto index = [](int x, int y, int rowWidth) {
      return static_cast<std::size_t>(y) * static_cast<std::size_t>(rowWidth) + static_cast<std::size_t>(x);
    };
    const auto tap = [pad](int offset) { return static_cast<std::size_t>(offset + pad); };
    const auto count = static_cast<std::size_t>(width) * static_cast<std::size_t>(width);
    std::vector<float> alpha(count), horizontal(count);
    const auto sample = [&](int x, int y) {
      x = std::clamp(x, 0, source.width - 1);
      y = std::clamp(y, 0, source.height - 1);
      return static_cast<float>(source.rgba[index(x, y, source.width) * 4U + 3U]);
    };
    for (int y = 0; y < size; ++y) {
      for (int x = 0; x < size; ++x) {
        const float u = (static_cast<float>(x) + 0.5F - left) / scale;
        const float v = (static_cast<float>(y) + 0.5F - top) / scale;
        if (u < 0 || u > sourceWidth || v < 0 || v > sourceHeight) {
          continue;
        }
        const int ix = static_cast<int>(std::floor(u - 0.5F));
        const int iy = static_cast<int>(std::floor(v - 0.5F));
        const float fx = u - 0.5F - static_cast<float>(ix);
        const float fy = v - 0.5F - static_cast<float>(iy);
        alpha[index(x + pad, y + pad, width)] = std::lerp(
            std::lerp(sample(ix, iy), sample(ix + 1, iy), fx),
            std::lerp(sample(ix, iy + 1), sample(ix + 1, iy + 1), fx), fy
        );
      }
    }
    std::vector<float> kernel(tap(pad) + 1);
    float sum = 0;
    for (int i = -pad; i <= pad; ++i) {
      kernel[tap(i)] = std::exp(-static_cast<float>(i * i) / (2.0F * sigma * sigma));
      sum += kernel[tap(i)];
    }
    for (auto& weight : kernel) {
      weight /= sum;
    }
    for (int y = pad; y < size + pad; ++y) {
      for (int x = 0; x < width; ++x) {
        float value = 0;
        for (int dx = std::max(-pad, pad - x); dx <= std::min(pad, size + pad - 1 - x); ++dx) {
          value += alpha[index(x + dx, y, width)] * kernel[tap(dx)];
        }
        horizontal[index(x, y, width)] = value;
      }
    }
    ToplevelIconPixels result{.rgba = std::vector<std::uint8_t>(count * 4U, 255), .width = width, .height = width};
    for (int y = 0; y < width; ++y) {
      for (int x = 0; x < width; ++x) {
        float value = 0;
        for (int dy = std::max(-pad, pad - y); dy <= std::min(pad, size + pad - 1 - y); ++dy) {
          value += horizontal[index(x, y + dy, width)] * kernel[tap(dy)];
        }
        result.rgba[index(x, y, width) * 4U + 3U] = static_cast<std::uint8_t>(std::round(value));
      }
    }
    return result;
  }

} // namespace shell::dock
