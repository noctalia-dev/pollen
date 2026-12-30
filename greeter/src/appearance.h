#pragma once

#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/lock_appearance.h"
#include "ui/palette.h"

#include <ctime>
#include <glib.h>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <sys/types.h>

namespace pollen::desktop::ipc {
  struct LockAppearance;
}

namespace greeter {
  struct Pixels {
    int width, height;
    std::shared_ptr<GBytes> rgba;
  };

  struct Wallpaper {
    static Wallpaper parse(std::string path, std::optional<uid_t> owner = {});
    bool empty() const { return !color && image.empty() && !pixels; }
    std::shared_ptr<const Pixels> pixels;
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
    static bool readablePalette(const Palette& colors);

    const Wallpaper& wallpaper(const std::string& connector) const;
    Clock clock(std::time_t now) const;

    std::optional<Palette> colors;
    bool light = false;
    bool randomMask = false;
    pollen::desktop::ipc::appearance::Panel panel;
    float cornerRadiusScale = 1.0F;
    std::string fontFamily;
    double fontSize = pollen::desktop::ipc::fonts::defaultSize; // points
    std::string timeFormat;
    std::string dateFormat;
    Wallpaper fallback;
    std::map<std::string, Wallpaper> wallpapers;
  };
} // namespace greeter
