#pragma once

// NetworkManager D-Bus names, enum values and settings types shared by the NM service modules.

#include <cstdint>
#include <map>
#include <sdbus-c++/Types.h>
#include <string>
#include <string_view>

namespace nm_dbus {

  inline const sdbus::ServiceName kNmBusName{"org.freedesktop.NetworkManager"};

  inline const sdbus::ObjectPath kNmObjectPath{"/org/freedesktop/NetworkManager"};
  inline constexpr auto kNmInterface = "org.freedesktop.NetworkManager";
  inline constexpr auto kNmDeviceInterface = "org.freedesktop.NetworkManager.Device";
  inline constexpr auto kNmDeviceWirelessInterface = "org.freedesktop.NetworkManager.Device.Wireless";
  inline constexpr auto kNmSettingsInterface = "org.freedesktop.NetworkManager.Settings";
  inline const sdbus::ObjectPath kNmSettingsObjectPath{"/org/freedesktop/NetworkManager/Settings"};
  inline constexpr auto kNmSettingsConnectionInterface = "org.freedesktop.NetworkManager.Settings.Connection";

  // NM80211ApSecurityFlags bits we care about.
  inline constexpr std::uint32_t k_nm80211ApSecNone = 0x0;
  inline constexpr auto kNmActiveConnectionInterface = "org.freedesktop.NetworkManager.Connection.Active";
  inline constexpr auto kNmVpnConnectionInterface = "org.freedesktop.NetworkManager.VPN.Connection";
  inline constexpr auto kNmAccessPointInterface = "org.freedesktop.NetworkManager.AccessPoint";
  inline constexpr auto k_nmIp4ConfigInterface = "org.freedesktop.NetworkManager.IP4Config";
  inline constexpr auto kPropertiesInterface = "org.freedesktop.DBus.Properties";
  inline const sdbus::ServiceName kDbusBusName{"org.freedesktop.DBus"};
  inline const sdbus::ObjectPath kDbusObjectPath{"/org/freedesktop/DBus"};
  inline constexpr auto kDbusInterface = "org.freedesktop.DBus";

  using ConnectionSettings = std::map<std::string, std::map<std::string, sdbus::Variant>>;
  using VariantMap = std::map<std::string, sdbus::Variant>;
  inline constexpr std::string_view kNmWiredConnectionType = "802-3-ethernet";
  inline constexpr std::string_view kNmCellularConnectionType = "gsm";
  inline constexpr std::string_view kNmVpnConnectionType = "vpn";
  inline constexpr std::string_view kNmWireguardConnectionType = "wireguard";
  // 802-11-wireless.mode of a profile that runs the device as an access point.
  inline constexpr std::string_view kNmWifiModeAp = "ap";

  // NM80211Mode value of a Wi-Fi device running as an access point.
  inline constexpr std::uint32_t kNm80211ModeAp = 3;

  // NMDeviceType values from NetworkManager D-Bus API.
  inline constexpr std::uint32_t kNmDeviceTypeEthernet = 1;
  inline constexpr std::uint32_t kNmDeviceTypeWifi = 2;
  // Cellular modem managed through ModemManager (wwan).
  inline constexpr std::uint32_t kNmDeviceTypeModem = 8;
  // Aggregating/virtual links that carry a wired L3 connection (a default-route
  // bridge/bond is the user's real LAN link, shown as wired).
  inline constexpr std::uint32_t kNmDeviceTypeBond = 10;
  inline constexpr std::uint32_t kNmDeviceTypeVlan = 11;
  inline constexpr std::uint32_t kNmDeviceTypeBridge = 13;
  inline constexpr std::uint32_t kNmDeviceTypeTeam = 15;

  // NMDeviceState: a device between Prepare and Activated is mid-activation.
  inline constexpr std::uint32_t kNmDeviceStatePrepare = 40;
  inline constexpr std::uint32_t kNmDeviceStateActivated = 100;
  inline constexpr std::uint32_t kNmDeviceStateFailed = 120;

  // NMDeviceStateReason values a failed Wi-Fi activation reports.
  inline constexpr std::uint32_t kNmDeviceStateReasonIpConfigUnavailable = 5;
  inline constexpr std::uint32_t kNmDeviceStateReasonNoSecrets = 7;
  inline constexpr std::uint32_t kNmDeviceStateReasonSupplicantDisconnect = 8;
  inline constexpr std::uint32_t kNmDeviceStateReasonSupplicantTimeout = 11;
  inline constexpr std::uint32_t kNmDeviceStateReasonDhcpStartFailed = 15;
  inline constexpr std::uint32_t kNmDeviceStateReasonDhcpError = 16;
  inline constexpr std::uint32_t kNmDeviceStateReasonDhcpFailed = 17;
  inline constexpr std::uint32_t kNmDeviceStateReasonSsidNotFound = 53;

  // NMActiveConnectionState
  inline constexpr std::uint32_t kNmActiveConnectionStateActivating = 1;
  inline constexpr std::uint32_t kNmActiveConnectionStateActivated = 2;
  inline constexpr std::uint32_t kNmActiveConnectionStateDeactivated = 4;

  // NMSettingsConnectionFlags / NMSettingsUpdate2Flags.
  inline constexpr std::uint32_t kNmSettingsConnectionFlagUnsaved = 0x01;
  inline constexpr std::uint32_t k_nmSettingsUpdate2FlagToDisk = 0x01;

} // namespace nm_dbus
