#pragma once

#include "appearance.h"

#include <filesystem>
#include <glib.h>
#include <optional>

namespace greeter {
  inline constexpr auto sharedDirectory = "/var/lib/pollen-login-appearance";

  struct Shared {
    uid_t uid;
    std::string account;
    Appearance appearance;

    static std::optional<Shared> parse(GBytes* bytes);
    static std::optional<Shared> read(const std::filesystem::path& directory, uid_t owner);
    // A null input removes the published snapshot. Only the system service writes it.
    static bool replace(const std::filesystem::path& directory, uid_t owner, GBytes* data, bool resetDisplays = false);
    static bool writeDisplays(const std::filesystem::path& directory, uid_t owner, GVariant* displays);
  };
} // namespace greeter
