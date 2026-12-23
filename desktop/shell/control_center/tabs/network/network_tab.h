#pragma once

#include "core/timer_manager.h"
#include "dbus/network/network_types.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/network/credential_prompt.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class AccessPointRow;
class Button;
class CellularRow;
class ExternalIpService;
class Flex;
class Glyph;
class Label;
class ModemManagerService;
class NetworkSecretAgent;
class ScrollView;
class Toggle;
class INetworkService;

class NetworkTab : public Tab {
public:
  NetworkTab(
      INetworkService* network, NetworkSecretAgent* secrets, ExternalIpService* externalIp, ModemManagerService* modem
  );

  std::unique_ptr<Flex> create() override;
  const ScrollView* sizingScroll() const noexcept override { return m_listScroll; }
  void setActive(bool active) override;
  void onClose() override;

private:
  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  void onPanelCardOpacityChanged(float opacity) override;

  // A backend exists and its daemon is on the bus.
  bool networkAvailable() const noexcept;
  void syncCurrentConnection();
  void beginPendingAction(bool wasConnected);
  void requestWirelessEnabled(bool enabled);
  void handleWirelessEnabledCompletion(std::uint64_t generation, bool success);
  void rebuildApList(Renderer& renderer);
  // Pushes live signal values into the existing rows. Returns true if any changed.
  bool syncApRows();
  // Same for the cellular rows and the cellular toggle. Returns true if any changed.
  bool syncCellularRows();
  // GNOME-style mobile-data semantics when the network backend owns a saved gsm
  // connection (toggle reflects cellularActive); otherwise raw modem power.
  bool cellularToggleChecked() const;
  bool cellularToggleDisplayChecked() const;
  void requestCellularEnabled(bool enabled);
  std::string structureKey(const std::vector<AccessPointInfo>& aps, const std::vector<VpnConnectionInfo>& vpns) const;

  INetworkService* m_network = nullptr;
  ExternalIpService* m_externalIpService = nullptr;
  ModemManagerService* m_modem = nullptr;
  NetworkCredentialPrompt m_prompt;

  Flex* m_rootLayout = nullptr;
  Flex* m_portalRow = nullptr;
  Button* m_signIn = nullptr;
  Button* m_checkAgain = nullptr;
  Flex* m_currentGroup = nullptr;
  Flex* m_connectedHeader = nullptr;
  Collapsible* m_currentRow = nullptr;
  Glyph* m_currentIcon = nullptr;
  std::string m_currentSsid;
  Label* m_currentTitle = nullptr;
  Label* m_currentDetail = nullptr;
  ScrollView* m_listScroll = nullptr;
  Flex* m_list = nullptr;

  control_center::RadioControls m_radio;
  Button* m_disconnectButton = nullptr;
  bool m_vpnVisible = true;

  std::unordered_map<std::string, AccessPointRow*> m_apRows;

  Toggle* m_cellularToggle = nullptr;
  std::vector<CellularRow*> m_cellularRows;

  std::string m_lastStructureKey;
  float m_lastListWidth = -1.0F;

  bool m_active = false;

  // Connect/disconnect stays disabled from click until the state flips (or a
  // timeout), so a click on stale state cannot fire the inverse action.
  bool m_actionPending = false;
  bool m_actionPendingConnected = false;
  std::chrono::steady_clock::time_point m_actionPendingSince;

  bool m_wifiTogglePending = false;
  bool m_wifiToggleTarget = false;
  bool m_wifiToggleWriteComplete = false;
  bool m_wifiToggleTargetObserved = false;
  std::uint64_t m_wifiToggleRequestGeneration = 0;

  // A cellular request is only observable once ModemManager and NM have walked
  // the modem through enable/registration, so the switch shows the requested
  // position until then. It stays clickable: a second click just retargets.
  bool m_cellularTogglePending = false;
  bool m_cellularToggleTarget = false;
  std::chrono::steady_clock::time_point m_cellularTogglePendingSince;

  Timer m_actionPendingTimer;
  Timer m_cellularTogglePendingTimer;

  static constexpr std::chrono::seconds kActionPendingTimeout = std::chrono::seconds(6);
  static constexpr std::chrono::seconds kCellularPendingTimeout = std::chrono::seconds(25);
};