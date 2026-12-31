#pragma once

#include "appearance.h"
#include "login/files.h"

#include <filesystem>
#include <glib.h>
#include <optional>
#include <vector>

namespace greeter {
  struct PointerFrame {
    unsigned width, height, x, y;
    std::shared_ptr<GBytes> pixels;
  };
  using PointerImages = std::vector<PointerFrame>;

  struct Shared {
    uid_t uid;
    std::string account;
    Appearance appearance;

    static std::optional<Shared> parse(GBytes* bytes);
    static std::optional<Shared> read(const std::filesystem::path& directory, uid_t owner);
    // A null input removes the published snapshot. Only the system service writes it.
    static bool replace(const std::filesystem::path& directory, uid_t owner, GBytes* data, bool resetExtras = false);
    static bool writeLockOutput(const std::filesystem::path& directory, uid_t owner, std::string_view output);
    static bool writePointer(const std::filesystem::path& directory, uid_t owner, GVariant* pointer);
    static PointerImages readPointer(const std::filesystem::path& directory, uid_t owner);
    static bool writeDisplays(const std::filesystem::path& directory, uid_t owner, GVariant* displays);
  };
} // namespace greeter
