#pragma once
#include "bluetooth.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop::ipc::bluetooth {
  // NOLINTBEGIN(modernize-use-constraints)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Adapter, address, name)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Device, address, name, glyph, connected, connecting, trusted, battery)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Status, adapters, active, powered, discoverable, blocked, devices)
  NLOHMANN_JSON_SERIALIZE_ENUM(
      Action,
      {{Action::Invalid, nullptr},
       {Action::Enable, "enable"},
       {Action::Disable, "disable"},
       {Action::Show, "show"},
       {Action::Hide, "hide"},
       {Action::Scan, "scan"},
       {Action::RenameAdapter, "rename-adapter"},
       {Action::Connect, "connect"},
       {Action::Disconnect, "disconnect"},
       {Action::RenameDevice, "rename-device"},
       {Action::Trust, "trust"},
       {Action::Untrust, "untrust"},
       {Action::Forget, "forget"}}
  )
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Request, action, adapter, device, name)
  // NOLINTEND(modernize-use-constraints)
} // namespace pollen::desktop::ipc::bluetooth
