#include "login/handoff.h"

#include "appearance.h"
#include "render/codecs/codecs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace greeter {
  namespace {
    // Umbriel reads native XRGB8888 records. An empty connector is the fallback.
    struct Header {
      char name[64];
      std::uint32_t width, height;
    };

    std::uint32_t channel(float value) {
      return static_cast<std::uint32_t>(std::lround(255.0F * std::clamp(value, 0.0F, 1.0F)));
    }

    bool record(
        std::FILE* output, const std::string& connector, const Wallpaper& wallpaper, Color surface,
        std::size_t& remaining
    ) {
      Header header{};
      if (connector.size() >= sizeof(header.name) || remaining < sizeof(header) + 4) {
        return true;
      }
      std::memcpy(header.name, connector.data(), connector.size());
      const auto bg = wallpaper.color.value_or(surface);
      const auto r = channel(bg.r), g = channel(bg.g), b = channel(bg.b);
      const auto pixels = [&](int width, int height, const std::uint8_t* data, std::size_t size) {
        if (width <= 0
            || height <= 0
            || width > 16384
            || height > 16384
            || size != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4
            || size > remaining - sizeof(header)) {
          return true;
        }
        remaining -= sizeof(header) + size;
        header.width = static_cast<std::uint32_t>(width);
        header.height = static_cast<std::uint32_t>(height);
        if (std::fwrite(&header, sizeof(header), 1, output) != 1) {
          return false;
        }
        std::vector<std::uint32_t> row(header.width);
        for (int y = 0; y < height; ++y) {
          for (auto& pixel : row) {
            const auto blend = [alpha = data[3]](std::uint32_t color, std::uint32_t base) {
              return (color * alpha + base * (255U - alpha) + 127U) / 255U;
            };
            pixel = 0xff000000U | (blend(data[0], r) << 16) | (blend(data[1], g) << 8) | blend(data[2], b);
            data += 4;
          }
          if (std::fwrite(row.data(), sizeof(row[0]), row.size(), output) != row.size()) {
            return false;
          }
        }
        return true;
      };
      if (wallpaper.pixels) {
        const auto& image = *wallpaper.pixels;
        gsize size = 0;
        const auto* data = static_cast<const std::uint8_t*>(g_bytes_get_data(image.rgba.get(), &size));
        return pixels(image.width, image.height, data, size);
      }
      if (!wallpaper.image.empty()) {
        if (auto image = codecs::loadImageFile(wallpaper.image, 4096)) {
          return pixels(image->width, image->height, image->rgba.data(), image->rgba.size());
        }
      }
      const std::uint8_t clear[4]{};
      return pixels(1, 1, clear, sizeof(clear));
    }
  } // namespace

  bool writeHandoff(const Appearance& appearance, std::FILE* output) {
    std::size_t remaining = 128 * 1024 * 1024;
    if (!appearance.colors) {
      return false;
    }
    const auto surface = appearance.colors->surface;
    if (!record(output, {}, appearance.fallback, surface, remaining)) {
      return false;
    }
    for (const auto& [name, wallpaper] : appearance.wallpapers) {
      if (!name.empty() && !record(output, name, wallpaper, surface, remaining)) {
        return false;
      }
    }
    return std::fflush(output) == 0;
  }
} // namespace greeter
