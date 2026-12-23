#pragma once

#include "dbus/network/network_types.h"

#include <memory>
#include <vector>

class Flex;
class INetworkService;
class Node;

// The VPN profiles and the switch that shows them. Turning it off also disconnects them.
class VpnSection {
public:
  explicit VpnSection(INetworkService* network) : m_network(network) {}

  bool rowsVisible() const noexcept { return m_rowsVisible; }
  std::unique_ptr<Node> createSwitch(const std::vector<VpnConnectionInfo>& vpns, float scale);
  void addRows(Flex& group, const std::vector<VpnConnectionInfo>& vpns, float scale);

private:
  INetworkService* m_network = nullptr;
  bool m_rowsVisible = true;
};
