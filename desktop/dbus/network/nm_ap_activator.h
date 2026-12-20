#pragma once

#include "dbus/network/enterprise_credentials.h"
#include "dbus/network/network_types.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class NmSavedConnections;
class SystemBus;

namespace sdbus {
  class IProxy;
}

// Wi-Fi access point activation: activating a saved profile, creating an in-memory profile for a
// new network, and watching each activation to persist the profile on success or delete it (and
// notify the failure reason) when it does not complete.
class NmApActivator {
public:
  // `nm` is the owner's NetworkManager root proxy slot; it must outlive this object.
  // `onRefresh` asks the owner to re-read state; `onUserActionSettled` also forces the owner to
  // emit, so the UI observes the end of a user action even when the state is unchanged.
  NmApActivator(
      SystemBus& bus, const std::unique_ptr<sdbus::IProxy>& nm, NmSavedConnections& saved,
      std::function<void()> onRefresh, std::function<void()> onUserActionSettled
  );
  ~NmApActivator();

  NmApActivator(const NmApActivator&) = delete;
  NmApActivator& operator=(const NmApActivator&) = delete;

  // ActivateConnection("/") for an SSID with a saved profile. Returns false only on an immediate
  // dispatch error; a rejected request falls back to addAndActivate() when no credentials are needed.
  bool activateSaved(const AccessPointInfo& ap);
  // Creates an in-memory profile and activates it; it is persisted once activation succeeds.
  bool addAndActivate(
      const AccessPointInfo& ap, const std::optional<std::string>& psk,
      const std::optional<network_enterprise::EnterpriseCredentials>& credentials = std::nullopt
  );
  // Whether an activation for this SSID is still in flight.
  [[nodiscard]] bool hasPending(const std::string& ssid) const;
  // Frees finished activations; call only from an async reply context.
  void releaseRetired();
  // Drops every watch and in-flight reply.
  void clear();

private:
  struct PendingActivation;

  void watch(
      const std::string& ssid, const std::string& devicePath, const std::string& connectionPath,
      const std::string& activePath
  );
  void handleState(const std::string& activePath, std::uint32_t state);

  SystemBus& m_bus;
  const std::unique_ptr<sdbus::IProxy>& m_nm;
  NmSavedConnections& m_saved;
  std::function<void()> m_onRefresh;
  std::function<void()> m_onUserActionSettled;
  std::unordered_map<std::string, std::unique_ptr<PendingActivation>> m_pending;
  // Finished activations whose proxy may still be executing its own handler.
  std::vector<std::unique_ptr<PendingActivation>> m_retired;
  std::shared_ptr<int> m_lifetimeToken = std::make_shared<int>(0);
};
