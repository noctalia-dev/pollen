#include "icons/icon_resolver.h"
#include "pollen-desktop-ipc/client.h"
#include "render/codecs/codecs.h"
#include "render/core/image_resize.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace {
  std::string_view themeKey(std::string_view name) {
    return name.size() <= 255 && !name.contains('/') && name != "." && name != ".." ? name : std::string_view{};
  }

  // Pollen Desktop's choice when it runs, otherwise the toolkit's fallback themes.
  void selectTheme() {
    namespace ipc = pollen::desktop::ipc;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
    if (const auto theme = ipc::iconTheme(ipc::socketPath(), deadline)) {
      IconResolver::setThemeName(std::string(themeKey(theme->get_ref<const std::string&>())));
    }
  }

  std::optional<int> parseSize(std::string_view text) {
    int size = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), size);
    if (error != std::errc{} || end != text.data() + text.size() || size < 1 || size > 256) {
      return std::nullopt;
    }
    return size;
  }

  // One centered square of native-endian premultiplied ARGB32, or empty without a usable icon.
  std::vector<std::uint32_t> loadIcon(IconResolver& resolver, int size, const char* appId, const char* windowIcon) {
    AppIconRequest request;
    request.appId = themeKey(appId);
    request.windowIcon = themeKey(windowIcon);
    request.source = AppIconSource::WINDOW;
    const auto icon = resolver.resolveAppIcon(request, size);
    if (icon.empty()) {
      return {};
    }
    auto image = codecs::loadImageFile(icon.icon.path, size);
    if (!image || image->width < 1 || image->height < 1) {
      return {};
    }
    const int longest = std::max(image->width, image->height);
    const int width = std::max(1, image->width * size / longest);
    const int height = std::max(1, image->height * size / longest);
    if (longest != size) {
      image->rgba =
          resizeToRgba(image->rgba.data(), image->width, image->height, ResizeSourceLayout::Rgba, width, height);
      if (image->rgba.empty()) {
        return {};
      }
    }
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(size * size));
    const auto* src = image->rgba.data();
    for (int y = 0; y < height; ++y) {
      auto* row = pixels.data() + (y + (size - height) / 2) * size + (size - width) / 2;
      for (int x = 0; x < width; ++x, src += 4) {
        const std::uint32_t alpha = src[3];
        const auto channel = [alpha](std::uint32_t value) { return (value * alpha + 127) / 255; };
        row[x] = (alpha << 24) | (channel(src[0]) << 16) | (channel(src[1]) << 8) | channel(src[2]);
      }
    }
    return pixels;
  }
} // namespace

// Arguments: SIZE APP_ID WINDOW_ICON for each icon. Replies on stdout in the same order as soon as each is ready: a
// zero byte without an icon, otherwise a one followed by SIZE x SIZE pixels.
int main(int argc, char** argv) {
  if (argc < 4 || (argc - 1) % 3 != 0) {
    return 2;
  }
  selectTheme();
  IconResolver resolver;
  for (int i = 1; i < argc; i += 3) {
    const auto size = parseSize(argv[i]);
    if (!size) {
      return 2;
    }
    // Each icon gets its own time limit. Umbriel asks again for the ones after an icon that ends this process.
    ::alarm(5);
    const auto pixels = loadIcon(resolver, *size, argv[i + 1], argv[i + 2]);
    if (std::fputc(pixels.empty() ? 0 : 1, stdout) == EOF
        || std::fwrite(pixels.data(), sizeof(std::uint32_t), pixels.size(), stdout) != pixels.size()
        || std::fflush(stdout) != 0) {
      return 1;
    }
  }
  return 0;
}
