#pragma once

#include "dbus/network/nm_dbus.h"
#include "pollen-desktop-ipc/network.h"

#include <optional>

namespace nm_profile {
  using pollen::desktop::ipc::network::Profile;

  [[nodiscard]] std::optional<Profile> read(const nm_dbus::ConnectionSettings& settings, std::uint64_t version);
  [[nodiscard]] bool apply(nm_dbus::ConnectionSettings& settings, const Profile& original, const Profile& updated);
} // namespace nm_profile
