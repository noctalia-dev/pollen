#pragma once

#include "shell/control_center/tab.h"

#include <cstdint>
#include <memory>

class Flex;
class INetworkService;

// The Wi-Fi switch, scan button and scan spinner. The switch holds the requested position until the
// backend has both accepted the request and reported the new state.
class WifiRadio {
public:
  explicit WifiRadio(INetworkService* network) : m_network(network) {}

  std::unique_ptr<Flex> createControls(float scale);
  // Forgets the freed controls and keeps the pending request, for a rebuild of the list.
  void dropControls() { m_controls = {}; }
  // Forgets both.
  void reset();
  void sync();
  void requestEnabled(bool enabled);

private:
  void handleCompletion(std::uint64_t generation, bool success);

  INetworkService* m_network = nullptr;
  control_center::RadioControls m_controls;

  bool m_pending = false;
  bool m_target = false;
  bool m_writeComplete = false;
  bool m_targetObserved = false;
  std::uint64_t m_requestGeneration = 0;
};
