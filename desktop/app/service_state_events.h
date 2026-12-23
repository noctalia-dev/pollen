#pragma once

#include "hooks/battery_hook_state.h"

#include <cstdint>
#include <optional>
#include <string>

class HookManager;
class OsdOverlay;
class SoundPlayer;
class UPowerService;
enum class BluetoothStateChangeOrigin : std::uint8_t;
enum class NetworkChangeOrigin : std::uint8_t;
enum class PowerProfilesChangeOrigin : std::uint8_t;
struct BluetoothState;
struct NetworkState;
struct PowerProfilesState;

// Turns service state into events: compares each update with the last one and, when the value changed, runs the
// user's hook and plays the sound or shows the OSD. The first update of each service only sets the baseline.
class ServiceStateEvents {
public:
  ServiceStateEvents(const HookManager& hooks, OsdOverlay& osd) : m_hooks(hooks), m_osd(osd) {}

  void setBatteryBaseline(const UPowerService& upower);
  void onBatteryChanged(const UPowerService& upower, SoundPlayer* sounds);
  void onNetworkChanged(const NetworkState& state, NetworkChangeOrigin origin);
  void onBluetoothChanged(const BluetoothState& state, BluetoothStateChangeOrigin origin);
  void onPowerProfileChanged(const PowerProfilesState& state, PowerProfilesChangeOrigin origin);

private:
  const HookManager& m_hooks;
  OsdOverlay& m_osd;
  BatteryHookState m_batteryHookState;
  std::optional<bool> m_batteryPlugged;
  std::string m_batteryPeripheralPath;
  std::optional<bool> m_wirelessEnabled;
  std::string m_bluetoothAddress;
  std::optional<bool> m_bluetoothPowered;
  std::optional<std::string> m_powerProfile;
};
