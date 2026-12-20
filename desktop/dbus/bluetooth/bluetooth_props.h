#pragma once

#include "dbus/bluetooth/bluetooth_service.h"

#include <map>
#include <sdbus-c++/Types.h>
#include <string>

// Stateless decoding of org.bluez Adapter1, Device1 and Battery1 properties.
namespace bluetooth {

  using InterfaceProps = std::map<std::string, sdbus::Variant>;

  // Marks the adapter present and applies the Adapter1 properties in `props`. `rfkillSoftBlocked` is
  // the current rfkill state, combined with a BlueZ PowerState of "off-blocked".
  void readAdapterProps(const InterfaceProps& props, bool rfkillSoftBlocked, BluetoothState& out);
  // Applies the Device1 properties in `props`; absent properties keep their value.
  void mergeDeviceProps(const InterfaceProps& props, BluetoothDeviceInfo& out);
  // Applies Battery1.Percentage, replacing a UPower reading; clears the battery when disconnected.
  void mergeBatteryProps(const InterfaceProps& props, BluetoothDeviceInfo& out);

} // namespace bluetooth
