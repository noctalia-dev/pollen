#pragma once

#include <functional>
#include <memory>
#include <sdbus-c++/sdbus-c++.h>
#include <string>
#include <vector>

class SessionBus;

// org.kde.StatusNotifierWatcher: owns the name when free, else registers as a host with the external
// watcher (kded6 and others) and mirrors its item list. Takes the name over if the external owner leaves.
class TrayWatcher {
public:
  struct Hooks {
    // Owner mode: a client called RegisterStatusNotifierItem.
    std::function<void(const std::string& serviceOrPath, const std::string& senderBusName)> registerItem;
    // Client mode: the external watcher added or removed an item ("bus/path" or bus name).
    std::function<void(const std::string& service)> itemRegistered;
    std::function<void(const std::string& service)> itemUnregistered;
    // Client mode: the external watcher went away.
    std::function<void()> removeAllItems;
    std::function<std::vector<std::string>()> registeredItems;
    std::function<void()> discoverItems;
    std::function<void()> changed;
  };

  TrayWatcher(SessionBus& bus, Hooks hooks);
  ~TrayWatcher();

  TrayWatcher(const TrayWatcher&) = delete;
  TrayWatcher& operator=(const TrayWatcher&) = delete;

  // `dbus` is the org.freedesktop.DBus proxy; it must outlive this watcher.
  void start(sdbus::IProxy& dbus);
  // NameOwnerChanged for the watcher name.
  void onOwnerChanged(const std::string& old_owner);

  void notifyItemRegistered(const std::string& itemId);
  void notifyItemUnregistered(const std::string& itemId);

private:
  enum class Role { Owner, Client };

  [[nodiscard]] bool externalWatcherHasOwner() const;
  void startAsOwner();
  void startAsClient();
  void connectToExternal();
  void disconnectExternal();
  void onRegisterHost(const std::string& host);

  SessionBus& m_bus;
  Hooks m_hooks;
  sdbus::IProxy* m_dbus = nullptr;
  Role m_watcherRole = Role::Owner;
  std::string m_hostBusName;
  std::unique_ptr<sdbus::IObject> m_watcherObject;
  std::unique_ptr<sdbus::IProxy> m_watcherProxy;
  bool m_hostRegistered = true;
  bool m_externalWatcherConnected = false;
};
