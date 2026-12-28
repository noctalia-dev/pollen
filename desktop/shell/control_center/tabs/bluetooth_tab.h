#pragma once

#include "core/timer_manager.h"
#include "dbus/bluetooth/bluetooth_agent.h"
#include "dbus/bluetooth/bluetooth_service.h"
#include "shell/control_center/tab.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class BluetoothDeviceRow;
class Button;
class Flex;
class Input;
class Label;
class ScrollView;

class BluetoothTab : public Tab {
public:
  BluetoothTab(BluetoothService* service, BluetoothAgent* agent);
  ~BluetoothTab() override;

  std::unique_ptr<Flex> create() override;
  const ScrollView* sizingScroll() const noexcept override { return m_listScroll; }
  std::unique_ptr<Flex> createHeaderActions() override;
  void onClose() override;
  void setActive(bool active) override;

private:
  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  void onPanelCardOpacityChanged(float opacity) override;

  // Looks for devices once per visit, and again when Bluetooth is turned back on.
  void syncScan();
  void syncHeader();
  void syncPairingPrompt();
  void rebuildDeviceList(Renderer& renderer);
  // Pushes live metric values into the existing rows. Returns true if any changed.
  bool syncDeviceRows();
  std::string structureKey(const std::vector<BluetoothDeviceInfo>& devices) const;

  BluetoothService* m_service = nullptr;
  BluetoothAgent* m_agent = nullptr;

  Flex* m_rootLayout = nullptr;

  Flex* m_pairingPrompt = nullptr;
  Label* m_pairingTitle = nullptr;
  Label* m_pairingDetail = nullptr;
  Label* m_pairingCode = nullptr;
  Flex* m_pairingInputRow = nullptr;
  Input* m_pairingInput = nullptr;
  Flex* m_pairingButtonRow = nullptr;
  Button* m_pairingAccept = nullptr;
  Button* m_pairingTrustAndAllow = nullptr;

  ScrollView* m_listScroll = nullptr;
  Flex* m_list = nullptr;
  control_center::RadioControls m_radio;
  bool m_scanned = false;

  std::unordered_map<std::string, BluetoothDeviceRow*> m_deviceRows;

  // Order in which Available devices were first listed; new ones append so rows never move.
  std::unordered_map<std::string, std::uint64_t> m_firstSeen;
  std::uint64_t m_nextSeen = 0;
  // Defers rebuilds that only touch the Available section while a scan churns it.
  Timer m_rebuildTimer;
  std::chrono::steady_clock::time_point m_lastRebuildAt;

  std::string m_lastStructureKey;
  float m_lastListWidth = -1.0F;
};
