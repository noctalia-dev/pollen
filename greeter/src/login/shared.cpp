#include "login/shared.h"

#include "pollen-desktop-ipc/login.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace greeter {
  namespace {
    namespace wire = pollen::login;
    constexpr auto filename = "appearance";
    bool trustedDirectory(const std::filesystem::path& path, uid_t owner) {
      struct stat s{};
      return lstat(path.c_str(), &s) == 0 && S_ISDIR(s.st_mode) && s.st_uid == owner && !(s.st_mode & 0022);
    }

    bool valid(std::string_view text) {
      return text.size() <= 256 && std::ranges::none_of(text, [](unsigned char ch) { return ch < 32 || ch == 127; });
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
    if (header.version != 1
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
    gboolean light;
    double rounding;
    const char *account, *font, *time, *date;
    g_autoptr(GVariant) colors = nullptr;
    g_autoptr(GVariant) backgrounds = nullptr;
    g_autoptr(GVariant) images = nullptr;
    g_variant_get(
        data, "(u&sb&sid&s&s@a{ss}@a{ss}@a(ii))", &result.uid, &account, &light, &font, &style.fontSize, &rounding,
        &time, &date, &colors, &backgrounds, &images
    );
    namespace fonts = pollen::desktop::ipc::fonts;
    if (!*account
        || !valid(account)
        || !valid(font)
        || !valid(time)
        || !valid(date)
        || style.fontSize < fonts::minSize
        || style.fontSize > fonts::maxSize
        || !std::isfinite(rounding)
        || rounding < 0
        || rounding > 2
        || g_variant_n_children(colors) != kColorRoleTokens.size()
        || g_variant_n_children(backgrounds) > 65
        || g_variant_n_children(images) > 65) {
      return {};
    }
    result.account = account;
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
      if (!valid(name) || !valid(value)) {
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

  std::optional<Shared> Shared::read(const std::filesystem::path& directory, uid_t owner) {
    if (!trustedDirectory(directory, owner)) {
      return {};
    }
    g_autofd int fd = open((directory / filename).c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    struct stat s{};
    if (fd < 0
        || fstat(fd, &s) != 0
        || !S_ISREG(s.st_mode)
        || s.st_uid != owner
        || (s.st_mode & 0022)
        || s.st_size < 1
        || static_cast<std::size_t>(s.st_size) > wire::maxBytes) {
      return {};
    }
    g_autoptr(GMappedFile) mapping = g_mapped_file_new_from_fd(fd, FALSE, nullptr);
    if (!mapping) {
      return {};
    }
    g_autoptr(GBytes) bytes = g_mapped_file_get_bytes(mapping);
    return parse(bytes);
  }

  bool Shared::replace(const std::filesystem::path& directory, uid_t owner, GBytes* data) {
    if (mkdir(directory.c_str(), 0755) != 0 && errno != EEXIST) {
      return false;
    }
    if (!trustedDirectory(directory, owner)) {
      return false;
    }
    const auto file = directory / filename;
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
