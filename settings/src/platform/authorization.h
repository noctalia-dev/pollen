#pragma once

#include "ipc/authorization.h"

#include <gio/gio.h>

namespace pollen {
  // Only call from a worker. Reads should keep their short, non-interactive timeouts.
  inline GVariant* interactiveCall(
      GDBusConnection* bus, const char* service, const char* path, const char* interface, const char* method,
      GVariant* args, const GVariantType* reply, GCancellable* cancel, GError** error
  ) {
    return g_dbus_connection_call_sync(
        bus, service, path, interface, method, args, reply, G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION,
        static_cast<int>(ipc::authorizationTimeout.count()), cancel, error
    );
  }

  // Whether a system service refused a write because the user did not authorize it.
  inline bool authorizationDenied(const GError* error) {
    g_autofree char* remote = g_dbus_error_get_remote_error(error);
    return g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED)
        || g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_AUTH_FAILED)
        || (remote && ipc::authorizationDenied(remote));
  }
} // namespace pollen
