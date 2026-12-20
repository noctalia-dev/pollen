#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

enum class AppIconSource : std::uint8_t {
  WINDOW,
  DESKTOP,
};

struct ToplevelIconPixels {
  std::vector<std::uint8_t> rgba;
  int width = 0;
  int height = 0;
  std::uint64_t serial = 0;

  bool valid() const noexcept {
    return width > 0
        && height > 0
        && rgba.size() == 4ULL * static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
  }
};

struct AppIconRequest {
  std::string_view appId;
  // Omit to match the app ID against installed desktop entries. An explicit
  // (even empty) value identifies an entry the caller has already selected.
  std::optional<std::string_view> desktopIcon;
  std::string_view windowIcon;
  std::shared_ptr<const ToplevelIconPixels> windowPixels;
  std::string bundledIcon;
  AppIconSource source = AppIconSource::DESKTOP;
  bool preferSymbolic = false;
  std::span<const std::string> fallbackNames;
  std::string_view fallbackIcon = "application-x-executable";
};

struct ResolvedIcon {
  std::string path;
  bool symbolic = false;

  bool operator==(const ResolvedIcon&) const = default;
};

struct ResolvedAppIcon {
  ResolvedIcon icon;
  std::shared_ptr<const ToplevelIconPixels> pixels;

  bool empty() const noexcept { return !pixels && icon.path.empty(); }
  bool operator==(const ResolvedAppIcon&) const = default;
};
