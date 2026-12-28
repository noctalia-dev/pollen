#include "pollen-desktop-ipc/login.h"

#include "ipc/authorization.h"
#include "render/codecs/codecs.h"

#include <cstring>
#include <glib/gstdio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace pollen::login {
  namespace {
    GVariant* strings(const std::map<std::string, std::string>& values) {
      GVariantBuilder builder;
      g_variant_builder_init(&builder, G_VARIANT_TYPE("a{ss}"));
      for (const auto& [key, value] : values) {
        g_variant_builder_add(&builder, "{ss}", key.c_str(), value.c_str());
      }
      return g_variant_builder_end(&builder);
    }
  } // namespace

  int snapshot(const Source& source, GCancellable* cancel) {
    std::map<std::string, std::string> paths, backgrounds;
    g_autoptr(GVariantBuilder) images = g_variant_builder_new(G_VARIANT_TYPE("a(ii)"));
    std::vector<LoadedImageFile> frames;
    std::size_t total = 0;
    for (const auto& [connector, path] : source.wallpapers) {
      if (path.empty() || path.starts_with("color:")) {
        backgrounds[connector] = path;
        continue;
      }
      auto [it, first] = paths.try_emplace(path, std::to_string(paths.size()));
      backgrounds[connector] = it->second;
      if (!first) {
        continue;
      }
      if (!path.starts_with('/') || g_cancellable_is_cancelled(cancel)) {
        return -1;
      }
      // Decode in the user's process. Neither the system service nor the greeter opens a personal file.
      struct stat info{};
      if (stat(path.c_str(), &info) != 0
          || !S_ISREG(info.st_mode)
          || info.st_size <= 0
          || static_cast<std::size_t>(info.st_size) > maxBytes) {
        return -1;
      }
      auto image = codecs::loadImageFile(path, maxEdge);
      if (!image || image->rgba.size() > maxBytes - total) {
        return -1;
      }
      total += image->rgba.size();
      g_variant_builder_add(images, "(ii)", image->width, image->height);
      frames.push_back(std::move(*image));
    }
    g_autoptr(GVariant) data = g_variant_ref_sink(g_variant_new(
        "((usbsidss@a{ss}@a{ss}@a(ii))db)", getuid(), g_get_user_name(), source.light, source.family.c_str(),
        source.size, source.rounding, source.time.c_str(), source.date.c_str(), strings(source.colors),
        strings(backgrounds), g_variant_builder_end(images), static_cast<double>(source.panel.opacity),
        source.panel.blur
    ));
    const auto metadata = g_variant_get_size(data);
    if (metadata > maxMetadata) {
      return -1;
    }
    const Header header{.metadataSize = static_cast<std::uint32_t>(metadata)};
    const auto size = sizeof(header) + metadata + total;
    if (size > maxBytes || g_cancellable_is_cancelled(cancel)) {
      return -1;
    }
    g_autofd int fd = memfd_create("pollen-login", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0 || ftruncate(fd, static_cast<off_t>(size)) != 0) {
      return -1;
    }
    auto* buffer = mmap(nullptr, size, PROT_WRITE, MAP_SHARED, fd, 0);
    if (buffer == MAP_FAILED) {
      return -1;
    }
    auto* out = static_cast<std::uint8_t*>(buffer);
    std::memcpy(out, &header, sizeof(header));
    out += sizeof(header);
    g_variant_store(data, out);
    out += metadata;
    for (const auto& frame : frames) {
      std::memcpy(out, frame.rgba.data(), frame.rgba.size());
      out += frame.rgba.size();
    }
    if (munmap(buffer, size) != 0 || fcntl(fd, F_ADD_SEALS, seals) < 0) {
      return -1;
    }
    return std::exchange(fd, -1);
  }

  State request(const char* method, const Source* source, GCancellable* cancel, GVariant* payload) {
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, cancel, nullptr);
    if (!bus) {
      return State::Unavailable;
    }
    g_autoptr(GUnixFDList) files = nullptr;
    if (source) {
      g_autofd int fd = snapshot(*source, cancel);
      if (fd < 0) {
        return State::Wallpaper;
      }
      files = g_unix_fd_list_new();
      if (g_unix_fd_list_append(files, fd, nullptr) < 0) {
        return State::Failed;
      }
    }
    const bool interactive = std::string_view(method) == enable || std::string_view(method) == disable;
    g_autoptr(GError) error = nullptr;
    auto* args = payload ? g_variant_new_tuple(&payload, 1) : source ? g_variant_new("(h)", 0) : nullptr;
    g_autoptr(GVariant) reply = g_dbus_connection_call_with_unix_fd_list_sync(
        bus, service, object, service, method, args, G_VARIANT_TYPE("(u)"),
        interactive ? G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION : G_DBUS_CALL_FLAGS_NONE,
        interactive ? static_cast<int>(ipc::authorizationTimeout.count()) : 5000, files, nullptr, cancel, &error
    );
    if (!reply) {
      return (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN)
              || g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_NAME_HAS_NO_OWNER))
          ? State::Unavailable
          : State::Failed;
    }
    guint32 value = 0;
    g_variant_get(reply, "(u)", &value);
    return value <= static_cast<guint32>(State::Wallpaper) ? static_cast<State>(value) : State::Failed;
  }
} // namespace pollen::login
