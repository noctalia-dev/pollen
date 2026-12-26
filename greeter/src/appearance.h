#pragma once

#include "ui/palette.h"

#include <ctime>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace pollen::desktop::ipc {
  struct LockAppearance;
}

namespace greeter {
  struct Wallpaper {
    std::optional<Color> color;
    std::string image;
  };

  struct Clock {
    std::string time;
    std::string date;
  };

  struct Appearance {
    static Appearance query(std::string_view socket);
    static Appearance fromDesktop(pollen::desktop::ipc::LockAppearance settings);

    const Wallpaper& wallpaper(const std::string& connector) const;
    Clock clock(std::time_t now) const;

    std::optional<Palette> colors;
    bool light = false;
    bool randomMask = false;
    float cornerRadiusScale = 1.0F;
    std::string timeFormat;
    std::string dateFormat;
    Wallpaper fallback;
    std::map<std::string, Wallpaper> wallpapers;
  };
} // namespace greeter
