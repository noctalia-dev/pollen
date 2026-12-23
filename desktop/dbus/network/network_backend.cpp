#include "dbus/network/network_backend.h"

#include "core/log.h"
#include "dbus/network/iwd_service.h"
#include "dbus/network/network_manager_service.h"
#include "dbus/network/wpa_supplicant_service.h"
#include "dbus/system_bus.h"

#include <exception>

namespace {
  constexpr Logger kLog("app");
} // namespace

// NetworkManager is preferred, and its backend follows the bus name when NetworkManager starts later
// or restarts. When its unit is enabled but it is not running yet at startup, the backend waits for it:
// a wpa_supplicant on the bus then is NetworkManager's own. Otherwise a usable standalone wpa_supplicant
// or iwd takes over, and without one the NetworkManager backend still waits.
std::unique_ptr<INetworkService> createNetworkService(SystemBus& bus) {
  std::unique_ptr<INetworkService> service;
  try {
    service = std::make_unique<NetworkManagerService>(bus);
  } catch (const std::exception& e) {
    kLog.warn("NetworkManager backend disabled: {}", e.what());
  }
  if (service != nullptr && service->available()) {
    kLog.info("network service active");
    return service;
  }
  if (service != nullptr && bus.systemdUnitEnabled("NetworkManager.service")) {
    kLog.info("network service waiting for NetworkManager");
    return service;
  }
  try {
    service = std::make_unique<WpaSupplicantService>(bus);
    kLog.info("network service active (wpa_supplicant)");
  } catch (const std::exception& e) {
    kLog.warn("wpa_supplicant unavailable ({}), trying iwd", e.what());
    try {
      service = std::make_unique<IwdService>(bus);
      kLog.info("network service active (iwd)");
    } catch (const std::exception& e2) {
      kLog.warn("iwd unavailable ({})", e2.what());
    }
  }
  return service;
}
