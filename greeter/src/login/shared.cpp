#include "login/shared.h"

#include "pollen-desktop-ipc/login.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <glib/gstdio.h>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#include <toml++/toml.hpp>
#pragma GCC diagnostic pop

namespace greeter {
  namespace {
    namespace wire = pollen::login;
    constexpr auto filename = "appearance";
    constexpr auto pointerFile = "pointer";
    constexpr auto layoutFile = "outputs.toml";
    bool trustedDirectory(const std::filesystem::path& path, uid_t owner) {
      struct stat s{};
      return lstat(path.c_str(), &s) == 0 && S_ISDIR(s.st_mode) && s.st_uid == owner && !(s.st_mode & 0022);
    }

  } // namespace

  std::optional<Shared> Shared::parse(GBytes* bytes) {
    if (!bytes) {
      return {};
    }
    const auto size = g_bytes_get_size(bytes);
    wire::Header header{};
    if (size <= sizeof(header) || size > wire::maxBytes) {
      return {};
    }
    std::memcpy(&header, g_bytes_get_data(bytes, nullptr), sizeof(header));
    if (header.version != wire::Header{}.version
        || header.metadataSize == 0
        || header.metadataSize > wire::maxMetadata
        || header.metadataSize > size - sizeof(header)) {
      return {};
    }
    auto offset = sizeof(header) + header.metadataSize;
    g_autoptr(GBytes) metadata = g_bytes_new_from_bytes(bytes, sizeof(header), header.metadataSize);
    g_autoptr(GVariant) data =
        g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE(wire::signature), metadata, FALSE));
    if (!g_variant_is_normal_form(data)) {
      return {};
    }
    Shared result{};
    auto& style = result.appearance;
    gboolean light, blur;
    double rounding, opacity;
    const char *account, *font, *time, *date;
    g_autoptr(GVariant) colors = nullptr;
    g_autoptr(GVariant) backgrounds = nullptr;
    g_autoptr(GVariant) images = nullptr;
    g_variant_get(
        data, "(u&sb&sdd&s&s@a{ss}@a{ss}@a(ii)db)", &result.uid, &account, &light, &font, &style.fontSize, &rounding,
        &time, &date, &colors, &backgrounds, &images, &opacity, &blur
    );
    namespace fonts = pollen::desktop::ipc::fonts;
    if (!*account
        || !files::validText(account)
        || !files::validText(font)
        || !files::validText(time)
        || !files::validText(date)
        || !std::isfinite(style.fontSize)
        || style.fontSize < fonts::minSize
        || style.fontSize > fonts::maxSize
        || !std::isfinite(rounding)
        || rounding < 0
        || rounding > 2
        || !std::isfinite(opacity)
        || opacity < 0
        || opacity > 1
        || g_variant_n_children(colors) != kColorRoleTokens.size()
        || g_variant_n_children(backgrounds) > 65
        || g_variant_n_children(images) > 65) {
      return {};
    }
    result.account = account;
    style.panel = {static_cast<float>(opacity), blur != 0};
    style.light = light != 0;
    style.fontFamily = font;
    style.timeFormat = time;
    style.dateFormat = date;
    style.cornerRadiusScale = static_cast<float>(rounding);
    Palette palette;
    for (const auto& [role, token] : kColorRoleTokens) {
      const char* value = nullptr;
      if (!g_variant_lookup(colors, std::string(token).c_str(), "&s", &value)
          || strlen(value) != 9
          || !tryParseHexColor(value, colorForRole(palette, role))) {
        return {};
      }
    }
    if (!Appearance::readablePalette(palette)) {
      return {};
    }
    style.colors = palette;

    std::map<std::string, std::shared_ptr<Pixels>> pixels;
    for (gsize i = 0; i < g_variant_n_children(images); ++i) {
      int width, height;
      g_variant_get_child(images, i, "(ii)", &width, &height);
      if (width < 1 || height < 1 || width > wire::maxEdge || height > wire::maxEdge) {
        return {};
      }
      const auto length = static_cast<gsize>(width * height * 4);
      if (length > size - offset) {
        return {};
      }
      auto buffer = std::shared_ptr<GBytes>(g_bytes_new_from_bytes(bytes, offset, length), g_bytes_unref);
      offset += length;
      pixels.emplace(std::to_string(i), std::make_shared<Pixels>(width, height, std::move(buffer)));
    }
    if (offset != size) {
      return {};
    }
    GVariantIter entries;
    g_variant_iter_init(&entries, backgrounds);
    const char *name, *value;
    bool fallback = false;
    while (g_variant_iter_next(&entries, "{&s&s}", &name, &value)) {
      if (!files::validText(name) || !files::validText(value)) {
        return {};
      }
      Wallpaper wallpaper;
      if (std::string_view(value).starts_with("color:")) {
        wallpaper = Wallpaper::parse(value);
        if (!wallpaper.color) {
          return {};
        }
      } else if (*value) {
        const auto image = pixels.find(value);
        if (image == pixels.end()) {
          return {};
        }
        wallpaper.pixels = image->second;
      }
      if (!*name) {
        if (std::exchange(fallback, true)) {
          return {};
        }
        style.fallback = std::move(wallpaper);
      } else if (!style.wallpapers.emplace(name, std::move(wallpaper)).second) {
        return {};
      }
    }
    if (!fallback || std::ranges::any_of(pixels, [](const auto& entry) { return entry.second.use_count() == 1; })) {
      return {};
    }
    return result;
  }

  namespace {
    GBytes* readFile(const std::filesystem::path& directory, uid_t owner, const char* file, std::size_t limit) {
      if (!trustedDirectory(directory, owner)) {
        return {};
      }
      g_autofd int fd = open((directory / file).c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
      struct stat s{};
      if (fd < 0
          || fstat(fd, &s) != 0
          || !S_ISREG(s.st_mode)
          || s.st_uid != owner
          || (s.st_mode & 0022)
          || s.st_size < 1
          || static_cast<std::size_t>(s.st_size) > limit) {
        return {};
      }
      g_autoptr(GMappedFile) mapping = g_mapped_file_new_from_fd(fd, FALSE, nullptr);
      if (!mapping) {
        return {};
      }
      return g_mapped_file_get_bytes(mapping);
    }

    constexpr std::size_t maxPointerBytes = wire::pointerCount * (4 * wire::maxPointerEdge * wire::maxPointerEdge + 64);
    PointerImages decodePointer(GVariant* pointer) {
      if (!g_variant_is_of_type(pointer, G_VARIANT_TYPE(wire::pointerSignature))
          || g_variant_get_size(pointer) > maxPointerBytes
          || !g_variant_is_normal_form(pointer)
          || g_variant_n_children(pointer) != wire::pointerCount) {
        return {};
      }
      PointerImages images;
      for (unsigned index = 0; index < wire::pointerCount; ++index) {
        PointerFrame frame{};
        g_autoptr(GVariant) pixels = nullptr;
        g_variant_get_child(pointer, index, "(uuuu@ay)", &frame.width, &frame.height, &frame.x, &frame.y, &pixels);
        if (frame.width > wire::maxPointerEdge
            || frame.height > wire::maxPointerEdge
            || frame.x >= frame.width
            || frame.y >= frame.height
            || g_variant_get_size(pixels) != frame.width * frame.height * 4) {
          return {};
        }
        frame.pixels.reset(g_variant_get_data_as_bytes(pixels), g_bytes_unref);
        images.push_back(std::move(frame));
      }
      return images;
    }
  } // namespace

  bool Shared::writeLockOutput(const std::filesystem::path& directory, uid_t owner, std::string_view output) {
    if (!trustedDirectory(directory, owner) || !files::validText(output)) {
      return false;
    }
    const auto path = directory / files::lockOutputFile;
    if (output.empty()) {
      return unlink(path.c_str()) == 0 || errno == ENOENT;
    }
    return g_file_set_contents_full(
        path.c_str(), output.data(), static_cast<gssize>(output.size()), G_FILE_SET_CONTENTS_CONSISTENT, 0644, nullptr
    );
  }

  bool Shared::writePointer(const std::filesystem::path& directory, uid_t owner, GVariant* pointer) {
    if (!trustedDirectory(directory, owner)) {
      return false;
    }
    const auto path = directory / pointerFile;
    if (g_variant_is_of_type(pointer, G_VARIANT_TYPE(wire::pointerSignature)) && g_variant_n_children(pointer) == 0) {
      return unlink(path.c_str()) == 0 || errno == ENOENT;
    }
    if (decodePointer(pointer).empty()) {
      return false;
    }
    return g_file_set_contents_full(
        path.c_str(), static_cast<const char*>(g_variant_get_data(pointer)),
        static_cast<gssize>(g_variant_get_size(pointer)), G_FILE_SET_CONTENTS_CONSISTENT, 0644, nullptr
    );
  }

  PointerImages Shared::readPointer(const std::filesystem::path& directory, uid_t owner) {
    g_autoptr(GBytes) bytes = readFile(directory, owner, pointerFile, maxPointerBytes);
    if (!bytes) {
      return {};
    }
    g_autoptr(GVariant) pointer =
        g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE(wire::pointerSignature), bytes, FALSE));
    return decodePointer(pointer);
  }

  std::optional<Shared> Shared::read(const std::filesystem::path& directory, uid_t owner) {
    g_autoptr(GBytes) bytes = readFile(directory, owner, filename, wire::maxBytes);
    return parse(bytes);
  }

  bool Shared::writeDisplays(const std::filesystem::path& directory, uid_t owner, GVariant* displays) {
    if (!trustedDirectory(directory, owner)
        || !g_variant_is_of_type(displays, G_VARIANT_TYPE(wire::displaySignature))
        || g_variant_n_children(displays) > 32) {
      return false;
    }
    // Serialize only typed display fields. No file names or configuration fragments come from the client.
    toml::array rows;
    std::set<std::string> seen;
    bool active = false;
    GVariantIter it;
    g_variant_iter_init(&it, displays);
    const char *name, *monitor;
    gboolean enabled;
    int x, y, width, height, refresh, transform;
    double scale;
    while (g_variant_iter_next(
        &it, "(&s&sbiiiiidi)", &name, &monitor, &enabled, &x, &y, &width, &height, &refresh, &scale, &transform
    )) {
      if (!*name
          || !files::validText(name)
          || !files::validText(monitor)
          || !seen.insert(name).second
          || x < -65536
          || x > 65536
          || y < -65536
          || y > 65536
          || !std::isfinite(scale)
          || scale < 0.25
          || scale > 4
          || transform < 0
          || transform > 7
          || width < 0
          || width > 32768
          || height < 0
          || height > 32768
          || refresh < 0
          || refresh > 2000000
          || (enabled && (!width || !height || !refresh))) {
        return false;
      }
      active |= enabled != 0;
      rows.push_back(
          toml::table{
              {"name", name},
              {"monitor", monitor},
              {"enabled", enabled != 0},
              {"x", x},
              {"y", y},
              {"width", width},
              {"height", height},
              {"refresh_mhz", refresh},
              {"scale", scale},
              {"transform", transform}
          }
      );
    }
    if (!active) {
      return false;
    }
    std::ostringstream stream;
    stream << toml::table{{"display", std::move(rows)}};
    const auto contents = stream.view();
    return contents.size() <= 65536
        && g_file_set_contents_full(
               (directory / layoutFile).c_str(), contents.data(), static_cast<gssize>(contents.size()),
               static_cast<GFileSetContentsFlags>(G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE), 0644,
               nullptr
        );
  }

  bool Shared::replace(const std::filesystem::path& directory, uid_t owner, GBytes* data, bool resetExtras) {
    if (mkdir(directory.c_str(), 0755) != 0 && errno != EEXIST) {
      return false;
    }
    if (!trustedDirectory(directory, owner)) {
      return false;
    }
    const auto file = directory / filename;
    // Drop account-specific extras before a handover. Routine wallpaper updates leave them alone.
    if (!data || resetExtras) {
      for (const auto* extra : {layoutFile, pointerFile, files::lockOutputFile}) {
        if (unlink((directory / extra).c_str()) != 0 && errno != ENOENT) {
          return false;
        }
      }
    }
    if (!data) {
      return unlink(file.c_str()) == 0 || errno == ENOENT;
    }
    // One atomic replacement keeps ownership and all outputs together even across a failed write.
    return g_file_set_contents_full(
        file.c_str(), static_cast<const char*>(g_bytes_get_data(data, nullptr)),
        static_cast<gssize>(g_bytes_get_size(data)),
        static_cast<GFileSetContentsFlags>(G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE), 0644, nullptr
    );
  }
} // namespace greeter
