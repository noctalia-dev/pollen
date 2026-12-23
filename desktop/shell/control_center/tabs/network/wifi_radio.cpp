#include "shell/control_center/tabs/network/wifi_radio.h"

#include "dbus/network/inetwork_service.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"

std::unique_ptr<Flex> WifiRadio::createControls(float scale) {
  return m_controls.create(
      scale, m_network->state().wirelessEnabled, [this](bool enabled) { requestEnabled(enabled); },
      [this] { m_network->requestScan(); }
  );
}

void WifiRadio::reset() {
  dropControls();
  m_pending = false;
  m_writeComplete = false;
  m_targetObserved = false;
  ++m_requestGeneration;
}

void WifiRadio::sync() {
  // Without a network service there are no controls either.
  if (m_controls.power == nullptr) {
    return;
  }
  const NetworkState& s = m_network->state();
  if (m_pending) {
    if (s.wirelessEnabled == m_target) {
      m_targetObserved = true;
    }
    if (m_writeComplete && m_targetObserved) {
      m_pending = false;
      m_writeComplete = false;
      m_targetObserved = false;
    }
  }
  m_controls.sync(m_pending ? m_target : s.wirelessEnabled, !m_pending, s.scanning);
}

void WifiRadio::requestEnabled(bool enabled) {
  m_pending = true;
  m_target = enabled;
  m_writeComplete = false;
  m_targetObserved = false;
  const std::uint64_t generation = ++m_requestGeneration;
  m_controls.sync(enabled, false, false);
  m_network->setWirelessEnabled(enabled, [this, generation](bool success) { handleCompletion(generation, success); });
}

void WifiRadio::handleCompletion(std::uint64_t generation, bool success) {
  if (!m_pending || generation != m_requestGeneration) {
    return;
  }
  m_writeComplete = success;
  if (!success) {
    m_pending = false;
    m_targetObserved = false;
  }
  PanelManager::instance().requestUpdateOnly();
  PanelManager::instance().requestRedraw();
}
