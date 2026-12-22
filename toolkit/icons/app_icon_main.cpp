#include "icons/icon_resolver.h"
#include "pollen-desktop-ipc/client.h"
#include "render/codecs/codecs.h"
#include "render/core/image_resize.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>

namespace {
  std::string_view themeKey(std::string_view name) {
    return name.size() <= 255 && !name.contains('/') && name != "." && name != ".." ? name : std::string_view{};
  }

  void selectTheme() {
    namespace ipc = pollen::desktop::ipc;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
    if (const auto theme = ipc::iconTheme(ipc::socketPath(), deadline)) {
      IconResolver::setThemeName(std::string(themeKey(theme->get_ref<const std::string&>())));
    }
  }
} // namespace

// SIZE APP_ID WINDOW_ICON -> one square of native-endian premultiplied ARGB32 on stdout.
int main(int argc, char** argv) {
  if (argc != 4) {
    return 2;
  }
  const std::string_view arg(argv[1]);
  int size = 0;
  const auto [end, error] = std::from_chars(arg.data(), arg.data() + arg.size(), size);
  if (error != std::errc{} || end != arg.data() + arg.size() || size < 1 || size > 256) {
    return 2;
  }
  selectTheme();
  IconResolver resolver;
  AppIconRequest request;
  request.appId = themeKey(argv[2]);
  request.windowIcon = themeKey(argv[3]);
  request.source = AppIconSource::WINDOW;
  const auto icon = resolver.resolveAppIcon(request, size);
  if (icon.empty()) {
    return 1;
  }
  auto image = codecs::loadImageFile(icon.icon.path, size);
  if (!image || image->width < 1 || image->height < 1) {
    return 1;
  }
  const int longest = std::max(image->width, image->height);
  const int width = std::max(1, image->width * size / longest);
  const int height = std::max(1, image->height * size / longest);
  if (longest != size) {
    image->rgba =
        resizeToRgba(image->rgba.data(), image->width, image->height, ResizeSourceLayout::Rgba, width, height);
    if (image->rgba.empty()) {
      return 1;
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
  return std::fwrite(pixels.data(), sizeof(pixels.front()), pixels.size(), stdout) == pixels.size() ? 0 : 1;
}
