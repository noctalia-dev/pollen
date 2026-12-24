#include "features/cursors/themes.h"

#include "catalog/theme_index.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <X11/Xcursor/Xcursor.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <memory>
#include <set>

namespace pollen::cursors {
  namespace {
    namespace fs = std::filesystem;
    constexpr std::array<std::array<const char*, 3>, 6> shapes{{
        {"default", "left_ptr", "arrow"},
        {"pointer", "hand2", "hand1"},
        {"text", "xterm", "ibeam"},
        {"ew-resize", "sb_h_double_arrow", "h_double_arrow"},
        {"crosshair", "cross", "tcross"},
        {"wait", "watch", "progress"},
    }};

    std::vector<fs::path> searchPath() {
      std::vector<fs::path> roots;
      auto add = [&](fs::path path) {
        if (!path.empty() && !std::ranges::contains(roots, path)) {
          roots.push_back(std::move(path));
        }
      };
      const bool custom = g_getenv("XCURSOR_PATH") != nullptr;
      if (!custom) {
        add(fs::path(g_get_user_data_dir()) / "icons");
        add(fs::path(g_get_home_dir()) / ".icons");
      }
      for (auto part : StringUtils::split(XcursorLibraryPath(), ':')) {
        add(FileUtils::expandUserPath(std::string(part)));
      }
      if (!custom) {
        for (const auto* dir = g_get_system_data_dirs(); *dir; ++dir) {
          add(fs::path(*dir) / "icons");
        }
      }
      return roots;
    }

    bool hasCursors(const fs::path& directory) {
      std::error_code ec;
      for (const auto& names : shapes) {
        for (const char* name : names) {
          if (fs::is_regular_file(directory / name, ec)) {
            return true;
          }
        }
      }
      return false;
    }

    RgbaImage decode(const XcursorImage& image) {
      RgbaImage result{static_cast<int>(image.width), static_cast<int>(image.height), {}};
      result.rgba.reserve(image.width * image.height * 4);
      // Xcursor stores premultiplied ARGB words. The toolkit expects straight RGBA bytes.
      for (unsigned i = 0; i < image.width * image.height; ++i) {
        const auto pixel = image.pixels[i];
        const unsigned alpha = pixel >> 24;
        for (const auto shift : {16, 8, 0}) {
          const auto channel = (pixel >> shift) & 255U;
          result.rgba.push_back(
              static_cast<std::uint8_t>(alpha ? std::min(255U, (channel * 255 + alpha / 2) / alpha) : 0U)
          );
        }
        result.rgba.push_back(static_cast<std::uint8_t>(alpha));
      }
      return result;
    }

    std::vector<RgbaImage> samples(const fs::path& directory, const char* system) {
      std::vector<RgbaImage> images;
      for (const auto& names : shapes) {
        for (const char* name : names) {
          // Only the system default may fall back to another theme.
          constexpr int size = 32;
          if (!directory.empty() && !g_file_test((directory / name).c_str(), G_FILE_TEST_IS_REGULAR)) {
            continue;
          }
          std::unique_ptr<XcursorImage, decltype(&XcursorImageDestroy)> image(
              directory.empty() ? XcursorLibraryLoadImage(name, system, size)
                                : XcursorFilenameLoadImage((directory / name).c_str(), size),
              XcursorImageDestroy
          );
          if (image && image->width && image->height && image->width <= 512 && image->height <= 512) {
            images.push_back(decode(*image));
            break;
          }
        }
        if (images.size() == 4) {
          break;
        }
      }
      return images;
    }
  } // namespace

  Themes installed(std::string_view selected) {
    Themes result;
    const char* inherited = g_getenv("XCURSOR_THEME");
    const char* system = inherited && *inherited ? inherited : "default";
    result.current = selected.empty() ? system : selected;
    std::set<std::string> seen;
    fs::path preview;
    for (const auto& root : searchPath()) {
      auto* dir = g_dir_open(root.c_str(), 0, nullptr);
      if (!dir) {
        continue;
      }
      while (const char* id = g_dir_read_name(dir)) {
        const auto directory = root / id / "cursors";
        if (!g_utf8_validate(id, -1, nullptr)
            || seen.contains(id)
            || !g_file_test(directory.c_str(), G_FILE_TEST_IS_DIR)
            || !hasCursors(directory)) {
          continue;
        }
        if (auto label = themeLabel(root / id, "Icon Theme", nullptr, true)) {
          seen.emplace(id);
          if (result.current == id) {
            preview = directory;
          }
          addThemeChoice(result.choices, *label, id, selected, system);
        }
      }
      g_dir_close(dir);
    }
    if (selected.empty() && preview.empty()) {
      result.current.clear();
    }
    if (selected.empty() || !preview.empty()) {
      result.samples = samples(preview, system);
    }
    return result;
  }
} // namespace pollen::cursors
