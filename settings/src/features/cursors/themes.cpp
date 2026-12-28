#include "features/cursors/themes.h"

#include "catalog/theme_index.h"
#include "icons/icon_theme_config.h"
#include "pollen-desktop-ipc/login.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <X11/Xcursor/Xcursor.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <iterator>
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

    const char* systemTheme() {
      const char* inherited = g_getenv("XCURSOR_THEME");
      return inherited && *inherited ? inherited : "default";
    }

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

    using Cursor = std::unique_ptr<XcursorImage, decltype(&XcursorImageDestroy)>;
    Cursor load(const fs::path& directory, const char* system, const auto& names, int size) {
      for (const char* name : names) {
        if (!directory.empty() && !g_file_test((directory / name).c_str(), G_FILE_TEST_IS_REGULAR)) {
          continue;
        }
        Cursor image(
            directory.empty() ? XcursorLibraryLoadImage(name, system, size)
                              : XcursorFilenameLoadImage((directory / name).c_str(), size),
            XcursorImageDestroy
        );
        if (image
            && image->width <= login::maxPointerEdge
            && image->height <= login::maxPointerEdge
            && image->xhot < image->width
            && image->yhot < image->height) {
          return image;
        }
      }
      return Cursor(nullptr, XcursorImageDestroy);
    }

    std::vector<RgbaImage> samples(const fs::path& directory, const char* system) {
      std::vector<RgbaImage> images;
      for (const auto& names : shapes) {
        if (auto image = load(directory, system, names, 32)) {
          images.push_back(decode(*image));
        }
        if (images.size() == 4) {
          break;
        }
      }
      return images;
    }

    std::set<int> pointerSizes(const fs::path& directory) {
      // Use the ordinary pointer's nominal sizes. Frame dimensions can include
      // padding, and other shapes such as the wait animation may differ.
      for (const char* name : shapes.front()) {
        const auto file = directory / name;
        if (!g_file_test(file.c_str(), G_FILE_TEST_IS_REGULAR)) {
          continue;
        }
        std::unique_ptr<XcursorImages, decltype(&XcursorImagesDestroy)> images(
            XcursorFilenameLoadAllImages(file.c_str()), XcursorImagesDestroy
        );
        if (!images) {
          continue;
        }
        std::set<int> result;
        for (int j = 0; j < images->nimage; ++j) {
          const auto size = images->images[j]->size;
          if (size > 0 && size <= 512) {
            result.insert(static_cast<int>(size));
          }
        }
        if (!result.empty()) {
          return result;
        }
      }
      return {};
    }
  } // namespace

  GVariant* loginFrames(std::string_view selected, int size) {
    g_autoptr(GVariantBuilder) frames = g_variant_builder_new(G_VARIANT_TYPE(login::pointerSignature));
    const auto theme = selected.empty() ? std::string(systemTheme()) : std::string(selected);
    if (size > 0
        && size <= static_cast<int>(login::maxPointerEdge)
        && theme != "."
        && theme != ".."
        && !theme.contains('/')) {
      const auto roots = searchPath();
      auto frame = [&](unsigned index) {
        for (const auto& root : roots) {
          if (auto image = load(root / theme / "cursors", nullptr, shapes[index], size)) {
            return image;
          }
        }
        // Resolve inherited shapes through Xcursor, including the default theme.
        return load({}, theme.c_str(), shapes[index], size);
      };
      auto arrow = frame(0);
      if (arrow) {
        for (unsigned index = 0; index < login::pointerCount; ++index) {
          auto image = index == 0 ? Cursor(nullptr, XcursorImageDestroy) : frame(index);
          const auto& src = image ? *image : *arrow;
          auto* bytes = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, src.pixels, src.width * src.height * 4, 1);
          g_variant_builder_add(frames, "(uuuu@ay)", src.width, src.height, src.xhot, src.yhot, bytes);
        }
      }
    }
    return g_variant_ref_sink(g_variant_builder_end(frames));
  }

  std::set<int> sizes(std::string_view selected) {
    const auto roots = searchPath();
    std::vector<std::string> pending{selected.empty() ? systemTheme() : std::string(selected)};
    std::set<std::string> seen;
    for (std::size_t i = 0; i < pending.size(); ++i) {
      const auto theme = pending[i];
      if (theme.empty() || theme == "." || theme == ".." || theme.contains('/') || !seen.insert(theme).second) {
        continue;
      }
      for (const auto& root : roots) {
        const auto directory = root / theme;
        if (auto result = pointerSizes(directory / "cursors"); !result.empty()) {
          return result;
        }
        if (g_file_test((directory / "index.theme").c_str(), G_FILE_TEST_IS_REGULAR)) {
          std::ranges::copy(icon_theme::parseIndexTheme(directory.string()).second, std::back_inserter(pending));
        }
      }
    }
    return {};
  }

  Themes installed(std::string_view selected) {
    Themes result;
    const char* system = systemTheme();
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
