#pragma once

#include "dbus/network/network_types.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/network/cellular_section.h"
#include "shell/control_center/tabs/network/credential_prompt.h"
#include "shell/control_center/tabs/network/current_connection.h"
#include "shell/control_center/tabs/network/vpn_section.h"
#include "shell/control_center/tabs/network/wifi_radio.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class AccessPointRow;
class ExternalIpService;
class Flex;
class ModemManagerService;
class NetworkSecretAgent;
class ScrollView;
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
  void rebuildApList(Renderer& renderer);
  // Pushes live signal values into the existing rows. Returns true if any changed.
  bool syncApRows();
  std::string structureKey(const std::vector<AccessPointInfo>& aps, const std::vector<VpnConnectionInfo>& vpns) const;

  INetworkService* m_network = nullptr;
  ModemManagerService* m_modem = nullptr;
  CurrentConnectionCard m_current;
  NetworkCredentialPrompt m_prompt;
  WifiRadio m_wifiRadio;
  VpnSection m_vpn;
  CellularSection m_cellular;

  Flex* m_rootLayout = nullptr;
  ScrollView* m_listScroll = nullptr;
  Flex* m_list = nullptr;
  bool m_listEmpty = false;

  std::unordered_map<std::string, AccessPointRow*> m_apRows;

  std::string m_lastStructureKey;
  float m_lastListWidth = -1.0F;
};