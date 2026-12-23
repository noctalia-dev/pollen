#pragma once

#include "network.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop::ipc::network {
  // These serializers expand to nlohmann's own enable_if declarations.
  // NOLINTBEGIN(modernize-use-constraints)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Ip, method, addresses, gateway, dns, ignoreAutoDns)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Profile, uuid, name, kind, version, autoconnect, priority, ipv4, ipv6)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(
      Status, kind, ssid, interfaceName, ipv4, connected, connecting, wirelessEnabled, vpn, hotspot, managed, signIn,
      checking, profiles, operation, result
  )
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Edit, original, updated, token)
  // NOLINTEND(modernize-use-constraints)
} // namespace pollen::desktop::ipc::network
