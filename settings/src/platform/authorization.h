#pragma once

#include <algorithm>
#include <array>
#include <gio/gio.h>

namespace pollen {
  // Whether a system service refused a write because the user did not authorize it.
  inline bool authorizationDenied(const GError* error) {
    constexpr std::array names{
        "org.freedesktop.Accounts.Error.PermissionDenied",
        "org.freedesktop.DBus.Error.InteractiveAuthorizationRequired",
        "org.freedesktop.PolicyKit1.Error.Cancelled",
        "org.freedesktop.PolicyKit1.Error.NotAuthorized",
    };
    g_autofree char* remote = g_dbus_error_get_remote_error(error);
    return g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED)
        || g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_AUTH_FAILED)
        || std::ranges::any_of(names, [&](const char* name) { return g_strcmp0(remote, name) == 0; });
  }
} // namespace pollen
