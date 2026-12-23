#include "dbus/bluetooth/bluetooth_props.h"

#include "i18n/i18n.h"

#include <algorithm>
#include <string_view>

namespace {

  using bluetooth::InterfaceProps;

  template <typename T> std::optional<T> variantGet(const sdbus::Variant& value) {
    try {
      return value.get<T>();
    } catch (const sdbus::Error&) {
      return std::nullopt;
    }
  }

  BluetoothDeviceKind classifyIcon(std::string_view icon) {
    // See https://specifications.freedesktop.org/icon-naming-spec/latest/
    // BlueZ uses names like "audio-headset", "input-mouse", "phone", "computer".
    if (icon == "audio-headset") {
      return BluetoothDeviceKind::Headset;
    }
    if (icon == "audio-headphones") {
      return BluetoothDeviceKind::Headphones;
    }
    if (icon == "audio-card" || icon == "audio-speakers") {
      return BluetoothDeviceKind::Speaker;
    }
    if (icon == "input-mouse") {
      return BluetoothDeviceKind::Mouse;
    }
    if (icon == "input-keyboard") {
      return BluetoothDeviceKind::Keyboard;
    }
    if (icon == "input-gaming") {
      return BluetoothDeviceKind::Gamepad;
    }
    if (icon == "phone") {
      return BluetoothDeviceKind::Phone;
    }
    if (icon == "computer") {
      return BluetoothDeviceKind::Computer;
    }
    if (icon == "video-display") {
      return BluetoothDeviceKind::Tv;
    }
    return BluetoothDeviceKind::Unknown;
  }

  BluetoothDeviceKind classifyClass(std::uint32_t cod) {
    // Bluetooth Class of Device: bits 8-12 are Major Device Class.
    const std::uint32_t major = (cod >> 8) & 0x1FU;
    const std::uint32_t minor = (cod >> 2) & 0x3FU;
    switch (major) {
    case 0x01: // Computer
      return BluetoothDeviceKind::Computer;
    case 0x02: // Phone
      return BluetoothDeviceKind::Phone;
    case 0x04: // Audio/Video
      switch (minor) {
      case 0x01: // Wearable headset
      case 0x02: // Hands-free
        return BluetoothDeviceKind::Headset;
      case 0x06:
        return BluetoothDeviceKind::Headphones;
      case 0x05: // Loudspeaker
      case 0x07: // Portable audio
        return BluetoothDeviceKind::Speaker;
      case 0x04:
        return BluetoothDeviceKind::Microphone;
      case 0x0A: // Video display/loudspeaker
      case 0x0B: // Video display/conferencing
        return BluetoothDeviceKind::Tv;
      default:
        return BluetoothDeviceKind::Headphones;
      }
    case 0x05: // Peripheral
      switch (minor & 0x0FU) {
      case 0x01:
        return BluetoothDeviceKind::Keyboard;
      case 0x02:
        return BluetoothDeviceKind::Mouse;
      default:
        return BluetoothDeviceKind::Unknown;
      }
    case 0x07: // Wearable
      return BluetoothDeviceKind::Watch;
    case 0x08: // Toy / Gamepad
      return BluetoothDeviceKind::Gamepad;
    default:
      return BluetoothDeviceKind::Unknown;
    }
  }

} // namespace

namespace bluetooth {

  const char* deviceGlyph(BluetoothDeviceKind kind) {
    switch (kind) {
    case BluetoothDeviceKind::Headset:
      return "bluetooth-device-headset";
    case BluetoothDeviceKind::Headphones:
      return "bluetooth-device-headphones";
    case BluetoothDeviceKind::Earbuds:
      return "bluetooth-device-earbuds";
    case BluetoothDeviceKind::Speaker:
      return "bluetooth-device-speaker";
    case BluetoothDeviceKind::Microphone:
      return "bluetooth-device-microphone";
    case BluetoothDeviceKind::Mouse:
      return "bluetooth-device-mouse";
    case BluetoothDeviceKind::Keyboard:
      return "bluetooth-device-keyboard";
    case BluetoothDeviceKind::Phone:
      return "bluetooth-device-phone";
    case BluetoothDeviceKind::Computer:
      return "device-laptop";
    case BluetoothDeviceKind::Gamepad:
      return "bluetooth-device-gamepad";
    case BluetoothDeviceKind::Watch:
      return "bluetooth-device-watch";
    case BluetoothDeviceKind::Tv:
      return "bluetooth-device-tv";
    case BluetoothDeviceKind::Unknown:
    default:
      return "bluetooth-device-generic";
    }
  }

  void readAdapterProps(const InterfaceProps& props, bool rfkillSoftBlocked, BluetoothState& out) {
    out.adapterPresent = true;
    if (auto it = props.find("Address"); it != props.end()) {
      if (auto address = variantGet<std::string>(it->second)) {
        out.address = std::move(*address);
      }
    }
    if (auto it = props.find("Powered"); it != props.end()) {
      if (auto v = variantGet<bool>(it->second)) {
        out.powered = *v;
      }
    }
    bool powerStateBlocked = false;
    if (auto it = props.find("PowerState"); it != props.end()) {
      if (auto v = variantGet<std::string>(it->second)) {
        powerStateBlocked = (*v == "off-blocked");
      }
    }
    if (auto it = props.find("Discoverable"); it != props.end()) {
      if (auto v = variantGet<bool>(it->second)) {
        out.discoverable = *v;
      }
    }
    if (auto it = props.find("Pairable"); it != props.end()) {
      if (auto v = variantGet<bool>(it->second)) {
        out.pairable = *v;
      }
    }
    if (auto it = props.find("Discovering"); it != props.end()) {
      if (auto v = variantGet<bool>(it->second)) {
        out.discovering = *v;
      }
    }
    if (auto it = props.find("Alias"); it != props.end()) {
      if (auto v = variantGet<std::string>(it->second)) {
        out.adapterName = std::move(*v);
      }
    } else if (auto nameIt = props.find("Name"); nameIt != props.end() && out.adapterName.empty()) {
      if (auto v = variantGet<std::string>(nameIt->second)) {
        out.adapterName = std::move(*v);
      }
    }
    out.rfkillSoftBlocked = rfkillSoftBlocked || powerStateBlocked;
  }

  void mergeDeviceProps(const InterfaceProps& props, BluetoothDeviceInfo& out) {
    if (auto it = props.find("Adapter"); it != props.end()) {
      if (auto path = variantGet<sdbus::ObjectPath>(it->second)) {
        out.adapterPath = *path;
      }
    }
    if (auto it = props.find("Address"); it != props.end()) {
      if (auto v = variantGet<std::string>(it->second)) {
        out.address = std::move(*v);
      }
    }
    if (auto it = props.find("Alias"); it != props.end()) {
      if (auto v = variantGet<std::string>(it->second)) {
        out.alias = std::move(*v);
      }
    }
    if (out.alias.empty()) {
      if (auto it = props.find("Name"); it != props.end()) {
        if (auto v = variantGet<std::string>(it->second)) {
          out.alias = std::move(*v);
        }
      }
    }
    if (auto it = props.find("Paired"); it != props.end()) {
      if (auto v = variantGet<bool>(it->second)) {
        out.paired = *v;
      }
    }
    if (auto it = props.find("Trusted"); it != props.end()) {
      if (auto v = variantGet<bool>(it->second)) {
        out.trusted = *v;
      }
    }
    if (auto it = props.find("Connected"); it != props.end()) {
      if (auto v = variantGet<bool>(it->second)) {
        out.connected = *v;
        if (out.connected) {
          out.connecting = false;
        } else {
          out.hasBattery = false;
          out.batteryPercent = 0;
          out.batteryFromUPower = false;
        }
      }
    }
    if (auto it = props.find("RSSI"); it != props.end()) {
      if (auto v = variantGet<std::int16_t>(it->second)) {
        out.rssi = *v;
        out.hasRssi = true;
      }
    }
    BluetoothDeviceKind kindFromIcon = BluetoothDeviceKind::Unknown;
    if (auto it = props.find("Icon"); it != props.end()) {
      if (auto v = variantGet<std::string>(it->second)) {
        kindFromIcon = classifyIcon(*v);
      }
    }
    if (kindFromIcon != BluetoothDeviceKind::Unknown) {
      out.kind = kindFromIcon;
    } else if (auto it = props.find("Class"); it != props.end()) {
      if (auto v = variantGet<std::uint32_t>(it->second)) {
        const auto kindFromCod = classifyClass(*v);
        if (kindFromCod != BluetoothDeviceKind::Unknown) {
          out.kind = kindFromCod;
        }
      }
    }
    if (out.alias.empty()) {
      out.alias = out.address.empty() ? i18n::tr("control-center.bluetooth.unknown-device") : out.address;
    }
  }

  void mergeBatteryProps(const InterfaceProps& props, BluetoothDeviceInfo& out) {
    if (!out.connected) {
      out.hasBattery = false;
      out.batteryPercent = 0;
      out.batteryFromUPower = false;
      return;
    }
    if (auto it = props.find("Percentage"); it != props.end()) {
      if (auto v = variantGet<std::uint8_t>(it->second)) {
        out.hasBattery = true;
        // BlueZ's own reading wins over UPower.
        out.batteryPercent = *v;
        out.batteryFromUPower = false;
      }
    }
  }

} // namespace bluetooth
