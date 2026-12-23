#pragma once

#include "dbus/network/network_types.h"
#include "dbus/network/nm_dbus.h"

namespace nm_portal {
  [[nodiscard]] std::optional<NetworkPortal> read(const nm_dbus::VariantMap& properties);
}
