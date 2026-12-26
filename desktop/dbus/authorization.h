#pragma once

#include "ipc/authorization.h"

#include <sdbus-c++/IProxy.h>

namespace pollen::dbus {
  // Keep the main loop free while a service waits for the user's response.
  inline sdbus::AsyncMethodInvoker interactiveCall(sdbus::IProxy& proxy, const char* interface, const char* method) {
    auto call = proxy.callMethodAsync(method);
    call.onInterface(interface).withTimeout(ipc::authorizationTimeout);
    return call;
  }
} // namespace pollen::dbus
