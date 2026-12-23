#pragma once

#include <string>

struct BluetoothConfig {
  std::string preferredAdapter;
  // Connect paired, trusted devices when Bluetooth turns on, at startup, and after resume.
  bool connectWhenEnabled = false;
  // Show a notification when a Bluetooth device connects or disconnects.
  bool connectionNotifications = false;

  bool operator==(const BluetoothConfig&) const = default;
};
