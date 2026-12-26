#include "appearance.h"

#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/palette.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <unistd.h>
#include <utility>

namespace greeter {
  namespace ipc = pollen::desktop::ipc;
  namespace {
    Wallpaper decodeWallpaper(std::string path) {
      constexpr std::string_view prefix = "color:";
      if (path.starts_with(prefix)) {
        Color color;
        if (tryParseHexColor(std::string_view(path).substr(prefix.size()), color)) {
          return {.color = withAlpha(color, 1.0F)};
        }
      } else if (path.starts_with('/') && !path.contains('\0')) {
        // Check on the IPC worker, not while drawing. Never send a device or FIFO to an image worker.
        std::error_code error;
        if (std::filesystem::is_regular_file(path, error) && access(path.c_str(), R_OK) == 0) {
          return {.image = std::move(path)};
        }
      }
      return {};
    }

    bool readable(Color ink, Color background) {
      const auto a = relativeLuminance(ink);
      const auto b = relativeLuminance(background);
      return ink.a == 1 && background.a == 1 && std::max(a, b) + 0.05F >= 4.5F * (std::min(a, b) + 0.05F);
    }

    std::string format(const std::tm& local, const std::string& pattern, const char* fallback) {
      std::array<char, 256> buffer;
      auto size = pattern.empty() ? 0 : std::strftime(buffer.data(), buffer.size(), pattern.c_str(), &local);
      if (size == 0) {
        size = std::strftime(buffer.data(), buffer.size(), fallback, &local);
      }
      return {buffer.data(), size};
    }
  } // namespace

  Appearance Appearance::query(std::string_view socket) {
    Appearance result;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    auto settings = ipc::lockAppearance(socket, deadline);
    const auto reply = ipc::themePalette(socket, deadline);
    if (settings) {
      result = fromDesktop(std::move(*settings));
    }
    if (reply) {
      if (auto p = ipc::parsePalette(*reply); p
          && readable(p->onSurface, p->surfaceContainer)
          && readable(p->onSurface, p->surface)
          && readable(p->onPrimary, p->primary)) {
        result.light = reply->at(ipc::kPaletteLight).get<bool>();
        result.colors = *p;
      }
    }
    return result;
  }

  Appearance Appearance::fromDesktop(ipc::LockAppearance settings) {
    Appearance result;
    result.timeFormat = std::move(settings.timeFormat);
    result.dateFormat = std::move(settings.dateFormat);
    result.cornerRadiusScale = settings.cornerRadiusScale;
    result.randomMask = settings.passwordStyle == ipc::appearance::randomStyle;
    result.fallback = decodeWallpaper(std::move(settings.defaultPath));
    for (auto& [connector, path] : settings.wallpapers) {
      result.wallpapers.emplace(connector, decodeWallpaper(std::move(path)));
    }
    return result;
  }

  const Wallpaper& Appearance::wallpaper(const std::string& connector) const {
    const auto it = wallpapers.find(connector);
    return it == wallpapers.end() ? fallback : it->second;
  }

  Clock Appearance::clock(std::time_t now) const {
    std::tm local{};
    localtime_r(&now, &local);
    return {format(local, timeFormat, "%H:%M"), format(local, dateFormat, "%A, %x")};
  }
} // namespace greeter
