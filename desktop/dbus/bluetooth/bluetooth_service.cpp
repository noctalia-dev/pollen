#include "dbus/bluetooth/bluetooth_service.h"

#include "config/types/bluetooth.h"
#include "core/log.h"
#include "dbus/bluetooth/bluetooth_props.h"
#include "dbus/system_bus.h"
#include "dbus/upower/upower_service.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "system/rfkill_helper.h"
#include "util/string_utils.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <optional>
#include <ranges>
#include <sdbus-c++/IConnection.h>
#include <sdbus-c++/IProxy.h>
#include <sdbus-c++/Types.h>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog("bluetooth");

  const sdbus::ServiceName kBluezBusName{"org.bluez"};
  const sdbus::ObjectPath kRootPath{"/"};
  constexpr auto kAdapterInterface = "org.bluez.Adapter1";
  constexpr auto kDeviceInterface = "org.bluez.Device1";
  constexpr auto kBatteryInterface = "org.bluez.Battery1";
  constexpr auto kObjectManagerInterface = "org.freedesktop.DBus.ObjectManager";
  constexpr auto kPropertiesInterface = "org.freedesktop.DBus.Properties";

  using bluetooth::InterfaceProps;
  using ObjectInterfaces = std::map<std::string, InterfaceProps>;
  using ManagedObjects = std::map<sdbus::ObjectPath, ObjectInterfaces>;

  void applyRfkillState(BluetoothState& out) {
    out.rfkillSoftBlocked = isRfkillSoftBlocked(RfkillDeviceType::Bluetooth);
  }

} // namespace

struct BluetoothService::Impl {
  BluetoothService& self;
  SystemBus& bus;
  std::unique_ptr<sdbus::IProxy> root; // ObjectManager on "/"
  std::map<std::string, BluetoothState> adapters;
  std::map<std::string, std::vector<BluetoothDeviceInfo>> devicesByAdapter;
  std::string preferredAddress;
  sdbus::IProxy* adapter = nullptr; // Owned by objectProxies.
  std::unordered_map<std::string, std::unique_ptr<sdbus::IProxy>> objectProxies;
  std::string adapterPath;

  Impl(BluetoothService& s, SystemBus& b) : self(s), bus(b) {}

  sdbus::IProxy* ensureObjectProxy(const std::string& path) {
    auto it = objectProxies.find(path);
    if (it != objectProxies.end()) {
      return it->second.get();
    }
    std::unique_ptr<sdbus::IProxy> proxy;
    try {
      proxy = sdbus::createProxy(bus.connection(), kBluezBusName, sdbus::ObjectPath{path});
    } catch (const sdbus::Error& e) {
      kLog.debug("proxy create failed {}: {}", path, e.what());
      return nullptr;
    }
    proxy->uponSignal("PropertiesChanged")
        .onInterface(kPropertiesInterface)
        .call([this, objectPath = path](
                  const std::string& interfaceName, const InterfaceProps& changed,
                  const std::vector<std::string>& /*invalidated*/
              ) { onPropertiesChanged(objectPath, interfaceName, changed); });
    auto* raw = proxy.get();
    objectProxies.emplace(path, std::move(proxy));
    return raw;
  }

  void dropObjectProxy(const std::string& path) { objectProxies.erase(path); }

  void onInterfacesAdded(const sdbus::ObjectPath& path, const ObjectInterfaces& interfaces) {
    bool stateDirty = false;
    bool devicesDirty = false;
    if (auto it = interfaces.find(kAdapterInterface); it != interfaces.end()) {
      adoptAdapter(path, it->second);
      self.m_hasStateSnapshot = true;
      stateDirty = true;
      devicesDirty = selectAdapter();
    }

    if (auto it = interfaces.find(kDeviceInterface); it != interfaces.end()) {
      adoptDevice(path, it->second);
      ensureObjectProxy(path);
      devicesDirty = true;
    }
    if (auto it = interfaces.find(kBatteryInterface); it != interfaces.end()) {
      if (auto* dev = self.findDevice(path)) {
        bluetooth::mergeBatteryProps(it->second, *dev);
        devicesDirty = true;
      }
      ensureObjectProxy(path);
    }
    if (stateDirty) {
      self.emitState();
    }
    if (devicesDirty) {
      self.emitDevices();
    }
  }

  void onInterfacesRemoved(const sdbus::ObjectPath& path, const std::vector<std::string>& interfaces) {
    bool stateDirty = false;
    bool devicesDirty = false;
    for (const auto& iface : interfaces) {
      if (iface == kAdapterInterface) {
        adapters.erase(path);
        if (auto removed = devicesByAdapter.extract(path); !removed.empty()) {
          for (const auto& device : removed.mapped()) {
            self.m_localDeviceRequests.erase(device.path);
            dropObjectProxy(device.path);
          }
        }
        if (path == adapterPath) {
          adapter = nullptr;
        }
        selectAdapter();
        stateDirty = true;
        devicesDirty = true;
        dropObjectProxy(path);
      } else if (iface == kDeviceInterface) {
        for (auto& devices : std::views::values(devicesByAdapter)) {
          std::erase_if(devices, [&](const BluetoothDeviceInfo& d) { return d.path == path; });
        }
        self.m_localDeviceRequests.erase(path);
        devicesDirty = true;
        dropObjectProxy(path);
      } else if (iface == kBatteryInterface) {
        if (auto* dev = self.findDevice(path)) {
          dev->hasBattery = false;
          dev->batteryPercent = 0;
          dev->batteryFromUPower = false;
          devicesDirty = true;
        }
      }
    }
    if (stateDirty) {
      self.emitState();
    }
    if (devicesDirty) {
      self.emitDevices();
    }
  }

  void
  onPropertiesChanged(const std::string& objectPath, const std::string& interfaceName, const InterfaceProps& changed) {
    if (interfaceName == kAdapterInterface) {
      auto it = adapters.find(objectPath);
      if (it == adapters.end()) {
        return;
      }
      const auto previous = it->second;
      auto& next = it->second;
      bluetooth::readAdapterProps(changed, isRfkillSoftBlocked(RfkillDeviceType::Bluetooth), next);
      if (next == previous || objectPath != adapterPath) {
        return;
      }
      const bool poweredChanged = next.powered != previous.powered;
      self.emitState(
          poweredChanged ? self.consumePoweredChangeOrigin(next.powered) : BluetoothStateChangeOrigin::External
      );
      if (!next.discovering && previous.discovering) {
        self.m_discoveryTimer.stop();
      }
      if (poweredChanged) {
        if (next.powered) {
          self.requestConnectPass();
        } else {
          self.m_discoveryTimer.stop();
          self.cancelConnectPass();
        }
      }
      return;
    }
    if (interfaceName == kDeviceInterface) {
      if (auto* dev = self.findDevice(objectPath)) {
        BluetoothDeviceInfo updated = *dev;
        bluetooth::mergeDeviceProps(changed, updated);
        if (updated != *dev) {
          // The flip is read before the move overwrites the previous value; a Connected entry in
          // the changed dict that matches the cached value (redundant BlueZ signal) stays silent.
          const bool connectedFlipped = updated.connected != dev->connected;
          *dev = std::move(updated);
          if (connectedFlipped && dev->adapterPath == adapterPath) {
            self.notifyConnectionChange(*dev);
          }
          self.emitDevices();
        }
      }
      return;
    }
    if (interfaceName == kBatteryInterface) {
      if (auto* dev = self.findDevice(objectPath)) {
        BluetoothDeviceInfo updated = *dev;
        bluetooth::mergeBatteryProps(changed, updated);
        if (updated != *dev) {
          *dev = std::move(updated);
          self.emitDevices();
        }
      }
    }
  }

  void adoptAdapter(const sdbus::ObjectPath& path, const InterfaceProps& props) {
    ensureObjectProxy(path);
    bluetooth::readAdapterProps(props, isRfkillSoftBlocked(RfkillDeviceType::Bluetooth), adapters[path]);
  }

  bool selectAdapter() {
    // A temporary fallback must not overwrite the preferred hardware address (bluetooth integration test).
    auto choice = adapters.find(adapterPath);
    if (!preferredAddress.empty()) {
      auto preferred = std::ranges::find_if(adapters, [this](const auto& entry) {
        return StringUtils::equalsInsensitive(entry.second.address, preferredAddress);
      });
      if (preferred != adapters.end()) {
        choice = preferred;
      }
    }
    if (choice == adapters.end() || preferredAddress.empty()) {
      choice = adapters.begin();
    }
    const auto path = choice == adapters.end() ? std::string{} : choice->first;
    if (path == adapterPath) {
      return false;
    }
    self.stopDiscovery();
    self.cancelConnectPass();
    self.m_pendingLocalPowered.reset();
    ++self.m_pendingPoweredRevision;
    adapterPath = path;
    adapter = path.empty() ? nullptr : ensureObjectProxy(path);
    self.requestConnectPass();
    return true;
  }

  void adoptDevice(const sdbus::ObjectPath& path, const InterfaceProps& props) {
    if (auto* existing = self.findDevice(path)) {
      bluetooth::mergeDeviceProps(props, *existing);
      return;
    }
    BluetoothDeviceInfo info;
    info.path = path;
    bluetooth::mergeDeviceProps(props, info);
    if (!info.adapterPath.empty()) {
      devicesByAdapter[info.adapterPath].push_back(std::move(info));
    }
  }

  void seedFromManagedObjects(const ManagedObjects& objects) {
    for (const auto& [path, interfaces] : objects) {
      if (auto it = interfaces.find(kAdapterInterface); it != interfaces.end()) {
        adoptAdapter(path, it->second);
      }
    }
    selectAdapter();
    for (const auto& [path, interfaces] : objects) {
      if (auto it = interfaces.find(kDeviceInterface); it != interfaces.end()) {
        adoptDevice(path, it->second);
        ensureObjectProxy(path);
        if (auto battIt = interfaces.find(kBatteryInterface); battIt != interfaces.end()) {
          if (auto* dev = self.findDevice(path)) {
            bluetooth::mergeBatteryProps(battIt->second, *dev);
          }
        }
      }
    }
  }
};

BluetoothService::BluetoothService(SystemBus& bus, UPowerService* upowerService)
    : m_impl(std::make_unique<Impl>(*this, bus)), m_upowerService(upowerService) {
  m_impl->root = sdbus::createProxy(bus.connection(), kBluezBusName, kRootPath);

  m_impl->root->uponSignal("InterfacesAdded")
      .onInterface(kObjectManagerInterface)
      .call([this](const sdbus::ObjectPath& path, const ObjectInterfaces& interfaces) {
        m_impl->onInterfacesAdded(path, interfaces);
      });
  m_impl->root->uponSignal("InterfacesRemoved")
      .onInterface(kObjectManagerInterface)
      .call([this](const sdbus::ObjectPath& path, const std::vector<std::string>& interfaces) {
        m_impl->onInterfacesRemoved(path, interfaces);
      });

  refresh();
}

BluetoothService::~BluetoothService() = default;

void BluetoothService::setStateCallback(StateCallback callback) { m_stateCallback = std::move(callback); }
void BluetoothService::setDevicesCallback(DevicesCallback callback) { m_devicesCallback = std::move(callback); }

std::string BluetoothService::firstConnectedAlias() const {
  const auto it = std::ranges::find(devices(), true, &BluetoothDeviceInfo::connected);
  return it != devices().end() ? it->alias : std::string{};
}

void BluetoothService::refresh() {
  if (m_impl == nullptr || m_impl->root == nullptr) {
    return;
  }
  m_impl->root->callMethodAsync("GetManagedObjects")
      .onInterface(kObjectManagerInterface)
      .uponReplyInvoke([this](std::optional<sdbus::Error> err, const ManagedObjects& objects) {
        if (err.has_value()) {
          kLog.debug("GetManagedObjects failed: {}", err->what());
          return;
        }
        const BluetoothState previous = state();
        // `connecting` is local state BlueZ does not report; keep it so a re-sync does not hide an
        // in-flight Connect() or let the connect pass dial the same device twice.
        std::vector<std::string> connectingPaths;
        for (const auto& dev : std::views::values(m_impl->devicesByAdapter) | std::views::join) {
          if (dev.connecting) {
            connectingPaths.push_back(dev.path);
          }
        }
        m_impl->devicesByAdapter.clear();
        m_impl->adapters.clear();
        m_impl->seedFromManagedObjects(objects);
        for (const auto& path : connectingPaths) {
          if (auto* dev = findDevice(path); dev != nullptr && !dev->connected) {
            dev->connecting = true;
          }
        }
        const BluetoothStateChangeOrigin origin = previous.powered != state().powered
            ? consumePoweredChangeOrigin(state().powered)
            : BluetoothStateChangeOrigin::External;
        m_hasStateSnapshot = true;
        emitState(origin);
        emitDevices();
        // Startup and resume are the only callers; a pass that is already queued or running is kept.
        if (state().powered) {
          requestConnectPass();
        } else {
          cancelConnectPass();
        }
      });
}

void BluetoothService::setPowered(bool enabled) {
  if (m_impl->adapter == nullptr) {
    return;
  }
  if (enabled) {
    const RfkillSwitchResult rfkillResult = setRfkillSoftBlocked(RfkillDeviceType::Bluetooth, false);
    if (rfkillResult.hardBlocked) {
      kLog.warn("setPowered: bluetooth rfkill reports a hard block");
    }
    if (!rfkillResult.success) {
      kLog.warn("setPowered: rfkill unblock failed ({}), trying BlueZ Powered anyway", rfkillResult.detail);
    }
    const bool wasSoftBlocked = state().rfkillSoftBlocked;
    applyRfkillState(m_impl->adapters.at(m_impl->adapterPath));
    if (wasSoftBlocked && !state().rfkillSoftBlocked) {
      emitState(BluetoothStateChangeOrigin::Pollen);
    }
  }
  const bool changesPower = enabled != state().powered;
  if (changesPower) {
    m_pendingLocalPowered = enabled;
    ++m_pendingPoweredRevision;
  }
  const auto pendingRevision = m_pendingPoweredRevision;
  try {
    if (!enabled) {
      stopDiscovery();
    }
    m_impl->adapter->setPropertyAsync("Powered")
        .onInterface(kAdapterInterface)
        .toValue(enabled)
        .uponReplyInvoke([this, enabled, changesPower, pendingRevision](std::optional<sdbus::Error> err) {
          if (err.has_value()) {
            if (changesPower && pendingRevision == m_pendingPoweredRevision && m_pendingLocalPowered == enabled) {
              m_pendingLocalPowered.reset();
            }
            kLog.warn("setPowered failed: {}", err->what());
            emitState();
          }
        });
  } catch (const sdbus::Error& e) {
    if (changesPower && pendingRevision == m_pendingPoweredRevision && m_pendingLocalPowered == enabled) {
      m_pendingLocalPowered.reset();
    }
    kLog.warn("setPowered failed: {}", e.what());
  }
}

void BluetoothService::setDiscoverable(bool enabled) {
  if (m_impl->adapter == nullptr) {
    return;
  }
  try {
    m_impl->adapter->setPropertyAsync("Discoverable")
        .onInterface(kAdapterInterface)
        .toValue(enabled)
        .uponReplyInvoke([](std::optional<sdbus::Error> err) {
          if (err.has_value()) {
            kLog.warn("setDiscoverable failed: {}", err->what());
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("setDiscoverable failed: {}", e.what());
  }
}

bool BluetoothService::rename(const std::string& devicePath, const std::string& name) {
  const bool local = devicePath.empty();
  auto* proxy = local ? m_impl->adapter : m_impl->ensureObjectProxy(devicePath);
  if (!proxy) {
    return false;
  }
  try {
    proxy->setPropertyAsync("Alias")
        .onInterface(local ? kAdapterInterface : kDeviceInterface)
        .toValue(name)
        .uponReplyInvoke([](std::optional<sdbus::Error> err) {
          if (err) {
            kLog.warn("Bluetooth rename failed: {}", err->what());
          }
        });
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("Bluetooth rename dispatch failed: {}", e.what());
    return false;
  }
}

void BluetoothService::startDiscovery() {
  if (!m_impl->adapter || !state().powered) {
    return;
  }
  // Rescan renews our window. BlueZ may also be scanning for another client.
  const bool scanning = m_discoveryTimer.active();
  m_discoveryTimer.start(std::chrono::seconds(10), [this] { stopDiscovery(); });
  if (scanning) {
    return;
  }
  try {
    m_impl->adapter->callMethodAsync("StartDiscovery")
        .onInterface(kAdapterInterface)
        .uponReplyInvoke([this, path = m_impl->adapterPath](std::optional<sdbus::Error> err) {
          if (err) {
            kLog.warn("StartDiscovery failed: {}", err->what());
            if (m_impl->adapterPath == path) {
              m_discoveryTimer.stop();
              emitState();
            }
          }
        });
  } catch (const sdbus::Error& e) {
    m_discoveryTimer.stop();
    kLog.warn("StartDiscovery dispatch failed: {}", e.what());
  }
}

void BluetoothService::stopDiscovery() {
  if (!m_discoveryTimer.active()) {
    return;
  }
  m_discoveryTimer.stop();
  if (!m_impl->adapter) {
    return;
  }
  try {
    m_impl->adapter->callMethodAsync("StopDiscovery")
        .onInterface(kAdapterInterface)
        .uponReplyInvoke([](std::optional<sdbus::Error> err) {
          if (err) {
            kLog.debug("StopDiscovery failed: {}", err->what());
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("StopDiscovery dispatch failed: {}", e.what());
  }
}

bool BluetoothService::connect(const std::string& devicePath) {
  m_localDeviceRequests[devicePath] = true;
  if (!dispatchConnect(devicePath, {})) {
    m_localDeviceRequests.erase(devicePath);
    return false;
  }
  return true;
}

bool BluetoothService::dispatchConnect(const std::string& devicePath, std::function<void()> onReply) {
  auto* proxy = m_impl->ensureObjectProxy(devicePath);
  if (proxy == nullptr) {
    return false;
  }
  if (auto* dev = findDevice(devicePath)) {
    dev->connecting = true;
    emitDevices();
  }
  try {
    proxy->callMethodAsync("Connect")
        .onInterface(kDeviceInterface)
        .uponReplyInvoke([this, devicePath, onReply = std::move(onReply)](std::optional<sdbus::Error> err) {
          if (err.has_value()) {
            kLog.warn("Device.Connect failed {}: {}", devicePath, err->what());
            // Only a connect the user asked for reports failure; connect-pass misses are routine.
            const bool local = m_localDeviceRequests.erase(devicePath) > 0;
            if (auto* dev = findDevice(devicePath)) {
              dev->connecting = false;
              if (local && m_connectionNotifications) {
                notify::error(
                    i18n::tr("notifications.internal.bluetooth"),
                    i18n::tr("notifications.internal.bluetooth-connect-failed-title", "device", dev->alias),
                    err->getMessage()
                );
              }
              emitDevices();
            }
          } else {
            settleLocalDeviceRequest(devicePath);
          }
          if (onReply) {
            onReply();
          }
        });
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("Device.Connect dispatch failed {}: {}", devicePath, e.what());
    if (auto* dev = findDevice(devicePath)) {
      dev->connecting = false;
      emitDevices();
    }
    return false;
  }
}

bool BluetoothService::disconnectDevice(const std::string& devicePath) {
  auto* proxy = m_impl->ensureObjectProxy(devicePath);
  if (proxy == nullptr) {
    return false;
  }
  m_localDeviceRequests[devicePath] = false;
  try {
    proxy->callMethodAsync("Disconnect")
        .onInterface(kDeviceInterface)
        .uponReplyInvoke([this, devicePath](std::optional<sdbus::Error> err) {
          if (err.has_value()) {
            kLog.warn("Device.Disconnect failed {}: {}", devicePath, err->what());
            m_localDeviceRequests.erase(devicePath);
            return;
          }
          settleLocalDeviceRequest(devicePath);
        });
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("Device.Disconnect dispatch failed {}: {}", devicePath, e.what());
    m_localDeviceRequests.erase(devicePath);
    return false;
  }
}

bool BluetoothService::pair(const std::string& devicePath) {
  auto* proxy = m_impl->ensureObjectProxy(devicePath);
  if (proxy == nullptr) {
    return false;
  }
  if (auto* dev = findDevice(devicePath)) {
    dev->connecting = true;
    emitDevices();
  }
  m_localDeviceRequests[devicePath] = true;
  try {
    proxy->callMethodAsync("Pair")
        .onInterface(kDeviceInterface)
        .uponReplyInvoke([this, devicePath](std::optional<sdbus::Error> err) {
          // Pairing normally brings the link up before Pair() replies, so that flip has already
          // consumed the entry; a device that pairs without connecting would otherwise leave it stale.
          m_localDeviceRequests.erase(devicePath);
          if (!err.has_value()) {
            setTrusted(devicePath, true);
            return;
          }
          kLog.warn("Device.Pair failed {}: {}", devicePath, err->what());
          if (auto* dev = findDevice(devicePath)) {
            dev->connecting = false;
            emitDevices();
          }
        });
    return true;
  } catch (const sdbus::Error& e) {
    m_localDeviceRequests.erase(devicePath);
    kLog.warn("Device.Pair dispatch failed {}: {}", devicePath, e.what());
    if (auto* dev = findDevice(devicePath)) {
      dev->connecting = false;
      emitDevices();
    }
    return false;
  }
}

void BluetoothService::setTrusted(const std::string& devicePath, bool trusted) {
  auto* proxy = m_impl->ensureObjectProxy(devicePath);
  if (proxy == nullptr) {
    return;
  }
  try {
    proxy->setPropertyAsync("Trusted")
        .onInterface(kDeviceInterface)
        .toValue(trusted)
        .uponReplyInvoke([devicePath](std::optional<sdbus::Error> err) {
          if (err.has_value()) {
            kLog.warn("setTrusted failed {}: {}", devicePath, err->what());
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("setTrusted failed {}: {}", devicePath, e.what());
  }
}

void BluetoothService::forget(const std::string& devicePath) {
  if (m_impl->adapter == nullptr) {
    return;
  }
  // Removing a connected device drops its link first; InterfacesRemoved clears the entry.
  if (const auto* dev = findDevice(devicePath); dev != nullptr && dev->connected) {
    m_localDeviceRequests[devicePath] = false;
  }
  try {
    m_impl->adapter->callMethodAsync("RemoveDevice")
        .onInterface(kAdapterInterface)
        .withArguments(sdbus::ObjectPath{devicePath})
        .uponReplyInvoke([this, devicePath](std::optional<sdbus::Error> err) {
          if (err.has_value()) {
            kLog.warn("RemoveDevice failed {}: {}", devicePath, err->what());
            m_localDeviceRequests.erase(devicePath);
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("RemoveDevice dispatch failed {}: {}", devicePath, e.what());
    m_localDeviceRequests.erase(devicePath);
  }
}

BluetoothDeviceInfo* BluetoothService::findDevice(const std::string& path) {
  auto all = std::views::values(m_impl->devicesByAdapter) | std::views::join;
  auto it = std::ranges::find(all, path, &BluetoothDeviceInfo::path);
  return it == all.end() ? nullptr : &*it;
}

void BluetoothService::notifyConnectionChange(const BluetoothDeviceInfo& dev) {
  // Consumed even with notifications off so a later toggle does not inherit stale entries.
  if (auto it = m_localDeviceRequests.find(dev.path);
      it != m_localDeviceRequests.end() && it->second == dev.connected) {
    m_localDeviceRequests.erase(it);
    return;
  }
  if (!m_connectionNotifications) {
    return;
  }
  // Powering the adapter off (here, rfkill, another tool) drops every link at once; BlueZ may report
  // the drops before or after Powered=false, and the pending local request covers the former.
  if (!dev.connected && (!state().powered || m_pendingLocalPowered == false)) {
    return;
  }
  const char* titleKey = dev.connected ? "notifications.internal.bluetooth-connected-title"
                                       : "notifications.internal.bluetooth-disconnected-title";
  notify::info(i18n::tr("notifications.internal.bluetooth"), i18n::tr(titleKey, "device", dev.alias), "");
}

void BluetoothService::settleLocalDeviceRequest(const std::string& devicePath) {
  auto it = m_localDeviceRequests.find(devicePath);
  if (it == m_localDeviceRequests.end()) {
    return;
  }
  // Already at the target on a successful reply: the flip either consumed the entry already or will
  // never come (device was in that state before the request).
  const auto* dev = findDevice(devicePath);
  if (dev == nullptr || dev->connected == it->second) {
    m_localDeviceRequests.erase(it);
  }
}

BluetoothStateChangeOrigin BluetoothService::consumePoweredChangeOrigin(bool powered) {
  if (!m_pendingLocalPowered.has_value()) {
    return BluetoothStateChangeOrigin::External;
  }
  const bool matchesLocalRequest = *m_pendingLocalPowered == powered;
  m_pendingLocalPowered.reset();
  return matchesLocalRequest ? BluetoothStateChangeOrigin::Pollen : BluetoothStateChangeOrigin::External;
}

const std::vector<BluetoothDeviceInfo>& BluetoothService::devices() const noexcept {
  static const std::vector<BluetoothDeviceInfo> empty;
  const auto it = m_impl->devicesByAdapter.find(m_impl->adapterPath);
  return it == m_impl->devicesByAdapter.end() ? empty : it->second;
}

const BluetoothState& BluetoothService::state() const noexcept {
  static const BluetoothState empty;
  auto it = m_impl->adapters.find(m_impl->adapterPath);
  return it == m_impl->adapters.end() ? empty : it->second;
}

const std::map<std::string, BluetoothState>& BluetoothService::adapters() const noexcept { return m_impl->adapters; }

void BluetoothService::applyConfig(const BluetoothConfig& config) {
  m_connectionNotifications = config.connectionNotifications;
  m_connectWhenEnabled = config.connectWhenEnabled;
  if (!m_connectWhenEnabled) {
    cancelConnectPass();
  }
  m_impl->preferredAddress = config.preferredAdapter;
  if (m_impl->selectAdapter()) {
    emitState(BluetoothStateChangeOrigin::Pollen);
    emitDevices();
  }
}

void BluetoothService::requestConnectPass() {
  if (!m_connectWhenEnabled || !state().powered || m_connectPassActive) {
    return;
  }
  m_connectPassActive = true;
  // The controller is not ready to connect the instant Powered flips.
  m_connectPassTimer.start(std::chrono::seconds(2), [this] { startConnectPass(); });
}

void BluetoothService::cancelConnectPass() {
  m_connectPassTimer.stop();
  m_connectQueue.clear();
  m_connectPassActive = false;
  // Replies to Connect() calls already sent must not advance a newer pass.
  ++m_connectPassGeneration;
}

void BluetoothService::startConnectPass() {
  if (!state().powered) {
    cancelConnectPass();
    return;
  }
  m_connectQueue.clear();
  for (const auto& dev : devices()) {
    m_connectQueue.push_back(dev.path);
  }
  connectNextQueued();
}

void BluetoothService::connectNextQueued() {
  while (!m_connectQueue.empty()) {
    const std::string path = std::move(m_connectQueue.front());
    m_connectQueue.pop_front();
    // Re-checked per step: a device may have reconnected itself or been connected manually while
    // earlier entries were paging.
    const auto* dev = findDevice(path);
    if (dev == nullptr || !dev->paired || !dev->trusted || dev->connected || dev->connecting) {
      continue;
    }
    const std::uint64_t generation = m_connectPassGeneration;
    if (dispatchConnect(path, [this, generation] {
          if (generation == m_connectPassGeneration) {
            connectNextQueued();
          }
        })) {
      return;
    }
  }
  m_connectPassActive = false;
}

void BluetoothService::emitState(BluetoothStateChangeOrigin origin) {
  if (m_stateCallback) {
    m_stateCallback(state(), origin);
  }
}

void BluetoothService::emitDevices() {
  // Merged on emit so devices adopted between UPower ticks pick up their battery.
  applyUPowerBattery();
  if (m_devicesCallback) {
    m_devicesCallback(devices());
  }
}

void BluetoothService::refreshBatteryFromUPower() {
  if (applyUPowerBattery() && m_devicesCallback) {
    m_devicesCallback(devices());
  }
}

bool BluetoothService::applyUPowerBattery() {
  auto active = m_impl->devicesByAdapter.find(m_impl->adapterPath);
  if (!m_upowerService || active == m_impl->devicesByAdapter.end()) {
    return false;
  }
  bool hasChange = false;
  for (auto& device : active->second) {
    const bool fromBluez = device.hasBattery && !device.batteryFromUPower;
    if (!device.connected || fromBluez || device.address.empty()) {
      continue;
    }

    const auto* info = m_upowerService->peripheralBatteryForSerial(device.address);
    if (info != nullptr) {
      const auto percent = static_cast<std::uint8_t>(std::clamp(std::lround(info->state.percentage), 0L, 100L));
      if (!device.hasBattery || device.batteryPercent != percent) {
        device.hasBattery = true;
        device.batteryPercent = percent;
        device.batteryFromUPower = true;
        hasChange = true;
        kLog.debug("upower battery {} -> {}%", device.address, percent);
      }
    } else if (device.batteryFromUPower) {
      device.hasBattery = false;
      device.batteryPercent = 0;
      device.batteryFromUPower = false;
      hasChange = true;
      kLog.debug("upower battery {} gone", device.address);
    }
  }

  return hasChange;
}
