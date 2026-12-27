#include "login/config.h"

#include "pollen-desktop-ipc/lock_appearance.h"
#include "pollen-desktop-ipc/palette.h"

#include <algorithm>
#include <filesystem>
#include <glib.h>
#include <utility>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#include <toml++/toml.hpp>
#pragma GCC diagnostic pop

namespace greeter {
  namespace ipc = pollen::desktop::ipc;
  namespace {
    std::string text(toml::node_view<const toml::node> node) {
      auto value = node.value<std::string>();
      if (!value || value->contains('\0')) {
        return {};
      }
      return std::move(*value);
    }

    std::optional<Palette> customPalette(const toml::table& table, bool light) {
      // Use the same base colors and derived roles as the bundled Pollen palette.
      nlohmann::json scheme;
      auto& variant = scheme[light ? "light" : "dark"];
      for (const auto& [key, node] : table) {
        const auto value = node.value<std::string_view>();
        if (!value
            || value->size() != 7
            || !value->starts_with('#')
            || !std::ranges::all_of(value->substr(1), [](char c) { return g_ascii_isxdigit(c); })) {
          return {};
        }
        variant[key.str()] = *value;
      }
      try {
        auto colors = ipc::loadPalette(scheme, light);
        if (Appearance::readablePalette(colors)) {
          return colors;
        }
      } catch (const nlohmann::json::exception&) {
        // A missing base color invalidates the entire palette.
      }
      return {};
    }

    Wallpaper installedWallpaper(bool light, uid_t owner) {
      const auto* name = light ? "sculpted_drift_light.webp" : "sculpted_drift_dark.webp";
      for (const auto* dir = g_get_system_data_dirs(); *dir; ++dir) {
        for (const auto* folder : {"backgrounds", "wallpapers"}) {
          const auto path = std::filesystem::path(*dir) / folder / "pollen/2027" / name;
          auto image = Wallpaper::parse(path.string(), owner);
          if (!image.empty()) {
            return image;
          }
        }
      }
      return {};
    }
  } // namespace

  void LoginConfig::parse(std::string_view contents, uid_t owner) {
    toml::table config;
    if (!contents.empty()) {
      try {
        config = toml::parse(contents);
      } catch (const toml::parse_error&) {
        // Keep login available with the built-in appearance and session order.
      }
    }
    const auto& table = std::as_const(config);
    if (const auto id = table["session"]["default"].value<std::string_view>(); id && SessionPreferences::validId(*id)) {
      sessions.m_default = *id;
    }
    const auto style = table["appearance"];
    if (style["theme_mode"]) {
      appearance.light = text(style["theme_mode"]) == "light";
      appearance.colors.reset();
    }
    if (const auto* colors = style["palette"].as_table()) {
      appearance.colors = customPalette(*colors, appearance.light);
    }
    if (style["font_family"]) {
      appearance.fontFamily = text(style["font_family"]);
    }
    if (const auto size = style["font_size"].value<int>();
        size && *size >= ipc::fonts::minSize && *size <= ipc::fonts::maxSize) {
      appearance.fontSize = *size;
    }
    if (const auto scale = style[ipc::appearance::cornerRadiusScale].value<double>();
        scale && *scale >= 0 && *scale <= 2) {
      appearance.cornerRadiusScale = static_cast<float>(*scale);
    }
    appearance.randomMask = text(style[ipc::appearance::passwordStyle]) == ipc::appearance::randomStyle;
    if (style[ipc::appearance::timeFormat]) {
      appearance.timeFormat = text(style[ipc::appearance::timeFormat]);
    }
    if (style[ipc::appearance::dateFormat]) {
      appearance.dateFormat = text(style[ipc::appearance::dateFormat]);
    }
    // Administrator backgrounds take priority even over a shared per-output image (sharedAppearance).
    if (style["wallpaper"]["path"]) {
      appearance.wallpapers.clear();
      appearance.fallback = Wallpaper::parse(text(style["wallpaper"]["path"]), owner);
    }
    if (appearance.fallback.empty()) {
      appearance.fallback = installedWallpaper(appearance.light, owner);
    }
    if (const auto* monitors = style[ipc::appearance::wallpapers].as_table()) {
      for (const auto& [connector, entry] : *monitors) {
        appearance.wallpapers.erase(std::string(connector.str()));
        auto wallpaper = Wallpaper::parse(text(toml::node_view{entry}["path"]), owner);
        if (!connector.str().empty() && !wallpaper.empty()) {
          appearance.wallpapers.emplace(connector.str(), std::move(wallpaper));
        }
      }
    }
  }
} // namespace greeter
