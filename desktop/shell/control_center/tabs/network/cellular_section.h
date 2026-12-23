#pragma once

#include "core/timer_manager.h"

#include <chrono>
#include <memory>
#include <vector>

class CellularRow;
class Flex;
class INetworkService;
class ModemManagerService;
class Node;
class Toggle;

// The mobile data switch and one row per modem. The switch and the rows only exist while both services do.
class CellularSection {
public:
  CellularSection(INetworkService* network, ModemManagerService* modem) : m_network(network), m_modem(modem) {}

  std::unique_ptr<Node> createSwitch(float scale);
  void addRows(Flex& group, float scale);
  // Forgets the freed nodes and keeps the pending request, for a rebuild of the list.
  void dropNodes();
  // Forgets both.
  void reset();
  // Pushes live modem values into the rows and the switch. Returns true if a row changed.
  bool sync();

private:
  // GNOME-style mobile-data semantics when the network backend owns a saved gsm
  // connection (the switch reflects cellularActive); otherwise raw modem power.
  bool enabled() const;
  // The requested position while a request is in flight, the observed one otherwise.
  bool displayEnabled() const;
  void requestEnabled(bool enabled);

  INetworkService* m_network = nullptr;
  ModemManagerService* m_modem = nullptr;

  Toggle* m_switch = nullptr;
  std::vector<CellularRow*> m_rows;

  // A cellular request is only observable once ModemManager and NM have walked
  // the modem through enable/registration, so the switch shows the requested
  // position until then. It stays clickable: a second click just retargets.
  bool m_pending = false;
  bool m_target = false;
  std::chrono::steady_clock::time_point m_pendingSince;
  Timer m_pendingTimer;
};
