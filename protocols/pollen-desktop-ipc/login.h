#pragma once

#include "lock_appearance.h"

#include <cstddef>
#include <cstdint>
#include <fcntl.h>
#include <gio/gio.h>
#include <map>
#include <string>

namespace pollen::login {
  inline constexpr auto service = "dev.noctalia.Pollen.Greeter";
  inline constexpr auto object = "/dev/noctalia/Pollen/Greeter";
  inline constexpr auto status = "Status";
  inline constexpr auto enable = "Enable";
  inline constexpr auto disable = "Disable";
  inline constexpr auto update = "Update";
  inline constexpr auto updateDisplays = "UpdateDisplays";
  inline constexpr auto updateLockOutput = "UpdateLockOutput";
  inline constexpr auto updatePointer = "UpdatePointer";
  // Default, link and text cursors. Each carries dimensions, hotspot and premultiplied ARGB pixels.
  inline constexpr auto pointerSignature = "a(uuuuay)";
  inline constexpr unsigned pointerCount = 3;
  inline constexpr unsigned maxPointerEdge = 512;
  // Connector, monitor identity, enabled, x, y, width, height, refresh (mHz), scale, Wayland transform.
  inline constexpr auto displaySignature = "a(ssbiiiiidi)";
  // A sealed file carries the account, mode, font, rounding, clock, palette,
  // connector-to-background map and unique RGBA images. No source paths cross the bus.
  // Keep the variable-length metadata separate so the privileged reader can validate
  // it in bounded time without walking millions of individual color channels.
  struct Header {
    std::uint32_t version = 3;
    std::uint32_t metadataSize = 0;
  };
  inline constexpr auto signature = "(usbsddssa{ss}a{ss}a(ii)db)";
  inline constexpr std::size_t maxMetadata = 64 * 1024;
  inline constexpr std::size_t maxBytes = 128 * 1024 * 1024;
  inline constexpr int maxEdge = 4096;
  inline constexpr int seals = F_SEAL_WRITE | F_SEAL_SHRINK | F_SEAL_GROW;
  enum class State : std::uint32_t { Off, Mine, Other, Unavailable, Denied, Failed, Wallpaper, Displays };

  struct Source {
    bool light = false;
    std::string family;
    double size = 0; // points
    desktop::ipc::appearance::Panel panel;
    double rounding = 1;
    std::string time, date;
    std::map<std::string, std::string> colors, wallpapers;
    bool operator==(const Source&) const = default;
  };

  // Worker only. Only Enable and Disable can ask for interactive authorization.
  State request(const char* method, const Source* source, GCancellable* cancel, GVariant* payload = nullptr);
  int snapshot(const Source& source, GCancellable* cancel);
} // namespace pollen::login
