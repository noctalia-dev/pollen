#pragma once

#include "core/timer_manager.h"

#include <chrono>
#include <memory>
#include <string>
#include <unordered_set>

class Button;
class Collapsible;
class ExternalIpService;
class Flex;
class Glyph;
class INetworkService;
class Label;
class ModemManagerService;

// The summary above the network list: what the machine is connected to, the button to disconnect or bring
// the wired link back, and the way through a captive portal.
class CurrentConnectionCard {
public:
  CurrentConnectionCard(INetworkService* network, ExternalIpService& externalIp, ModemManagerService* modem);

  std::unique_ptr<Flex> create(float scale);
  // Forgets the freed nodes and the pending action.
  void reset();
  // An empty list already says there is no connection, so the summary hides unless it offers an action.
  void sync(bool listEmpty);

  // Follows the connected Wi-Fi network. The details stay open if they were, or if its list row was.
  void rebuildDetails(float scale, const std::unordered_set<std::string>& expandedSsids);
  // SSID as of the last rebuildDetails(), empty without a primary Wi-Fi network.
  const std::string& ssid() const noexcept { return m_ssid; }
  bool expanded() const;

  // Drops the primary connection, unless an earlier action is still pending.
  void disconnect();

private:
  void beginPendingAction(bool wasConnected);

  INetworkService* m_network = nullptr;
  ExternalIpService& m_externalIp;
  ModemManagerService* m_modem = nullptr;

  Flex* m_group = nullptr;
  Flex* m_connectedHeader = nullptr;
  Collapsible* m_row = nullptr;
  Glyph* m_icon = nullptr;
  Label* m_title = nullptr;
  Label* m_detail = nullptr;
  Button* m_actionButton = nullptr;
  Flex* m_portalRow = nullptr;
  Button* m_signIn = nullptr;
  Button* m_checkAgain = nullptr;
  std::string m_ssid;

  // Connect/disconnect stays disabled from click until the state flips (or a
  // timeout), so a click on stale state cannot fire the inverse action.
  bool m_actionPending = false;
  bool m_actionPendingConnected = false;
  std::chrono::steady_clock::time_point m_actionPendingSince;
  Timer m_actionPendingTimer;
};
