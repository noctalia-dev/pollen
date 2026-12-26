#pragma once

#include <chrono>
#include <string_view>

namespace pollen::ipc {
  // Only for calls that can wait for a person to authorize a change.
  inline constexpr std::chrono::milliseconds authorizationTimeout = std::chrono::minutes{2};

  constexpr bool authorizationDenied(std::string_view name) {
    return name == "org.freedesktop.DBus.Error.AccessDenied"
        || name == "org.freedesktop.DBus.Error.AuthFailed"
        || name == "org.freedesktop.DBus.Error.InteractiveAuthorizationRequired"
        || name == "org.freedesktop.PolicyKit1.Error.Cancelled"
        || name == "org.freedesktop.PolicyKit1.Error.NotAuthorized"
        || name == "org.freedesktop.Accounts.Error.PermissionDenied"
        || name == "org.freedesktop.NetworkManager.PermissionDenied"
        || name == "org.freedesktop.NetworkManager.Settings.PermissionDenied";
  }
} // namespace pollen::ipc
