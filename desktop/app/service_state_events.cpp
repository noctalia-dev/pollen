#include "app/service_state_events.h"

#include "application_internal.h"
#include "dbus/bluetooth/bluetooth_service.h"
#include "dbus/network/inetwork_service.h"
#include "dbus/upower/upower_service.h"
#include "hooks/hook_manager.h"
#include "pipewire/sound_player.h"
#include "shell/osd/osd_overlay.h"

#include <string_view>

namespace {
  std::string_view powerProfileOriginName(PowerProfilesChangeOrigin origin) {
    switch (origin) {
    case PowerProfilesChangeOrigin::Pollen:
      return "pollen";
    case PowerProfilesChangeOrigin::External:
      return "external";
    }
    return "external";
  }
} // namespace

void ServiceStateEvents::setBatteryBaseline(const UPowerService& upower) {
  m_batteryPeripheralPath = upower.statePeripheralPath();
  m_batteryPlugged = upower.externalPowerConnected();
  m_batteryHookState.reset(upower.state());
}

void ServiceStateEvents::onBatteryChanged(const UPowerService& upower, SoundPlayer* sounds) {
  const auto& state = upower.state();
  // Without a system battery the default state follows the lowest-charged peripheral. When that
  // selection moves to another device, rebaseline instead of reporting the new device's charge
  // state as a plug/unplug or a battery hook transition.
  if (upower.statePeripheralPath() != m_batteryPeripheralPath) {
    setBatteryBaseline(upower);
    return;
  }
  const auto plugged = upower.externalPowerConnected();
  if (plugged.has_value()) {
    if (m_batteryPlugged.has_value() && *m_batteryPlugged != *plugged && sounds != nullptr) {
      sounds->play(*plugged ? SoundPlayer::kEventPowerPlug : SoundPlayer::kEventPowerUnplug);
    }
    m_batteryPlugged = plugged;
  } else if (!state.isPresent) {
    m_batteryPlugged.reset();
  }
  for (const auto& event : m_batteryHookState.update(state)) {
    if (event.env.empty()) {
      m_hooks.fire(event.kind);
    } else {
      m_hooks.fire(event.kind, event.env);
    }
  }
}

void ServiceStateEvents::onNetworkChanged(const NetworkState& state, NetworkChangeOrigin origin) {
  if (!m_wirelessEnabled.has_value()) {
    m_wirelessEnabled = state.wirelessEnabled;
    return;
  }
  const bool prev = *m_wirelessEnabled;
  if (prev != state.wirelessEnabled) {
    if (origin != NetworkChangeOrigin::Pollen) {
      m_osd.show(wifiOsdContent(state.wirelessEnabled));
    }
    if (state.wirelessEnabled) {
      m_hooks.fire(HookKind::WifiEnabled);
    } else {
      m_hooks.fire(HookKind::WifiDisabled);
    }
  }
  m_wirelessEnabled = state.wirelessEnabled;
}

void ServiceStateEvents::onBluetoothChanged(const BluetoothState& state, BluetoothStateChangeOrigin origin) {
  // Switching between two radios with different power states is not a power event.
  if (!m_bluetoothPowered.has_value() || m_bluetoothAddress != state.address) {
    m_bluetoothAddress = state.address;
    m_bluetoothPowered = state.powered;
    return;
  }
  const bool prev = *m_bluetoothPowered;
  if (prev != state.powered) {
    if (origin != BluetoothStateChangeOrigin::Pollen) {
      m_osd.show(bluetoothOsdContent(state.powered));
    }
    if (state.powered) {
      m_hooks.fire(HookKind::BluetoothEnabled);
    } else {
      m_hooks.fire(HookKind::BluetoothDisabled);
    }
  }
  m_bluetoothPowered = state.powered;
}

void ServiceStateEvents::onPowerProfileChanged(const PowerProfilesState& state, PowerProfilesChangeOrigin origin) {
  if (state.activeProfile.empty()) {
    return;
  }
  if (!m_powerProfile.has_value()) {
    m_powerProfile = state.activeProfile;
    return;
  }
  const std::string prev = *m_powerProfile;
  if (prev != state.activeProfile) {
    if (origin != PowerProfilesChangeOrigin::Pollen) {
      m_osd.show(powerProfileOsdContent(state.activeProfile));
    }
    m_hooks.fire(
        HookKind::PowerProfileChanged,
        {{"POLLEN_DESKTOP_POWER_PROFILE", state.activeProfile},
         {"POLLEN_DESKTOP_POWER_PROFILE_PREVIOUS", prev},
         {"POLLEN_DESKTOP_POWER_PROFILE_ORIGIN", std::string(powerProfileOriginName(origin))}}
    );
  }
  m_powerProfile = state.activeProfile;
}
