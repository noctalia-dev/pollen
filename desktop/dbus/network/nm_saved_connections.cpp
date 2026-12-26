#include "dbus/network/nm_saved_connections.h"

#include "core/log.h"
#include "dbus/authorization.h"
#include "dbus/network/nm_dbus.h"
#include "dbus/network/nm_profile.h"
#include "dbus/system_bus.h"

#include <algorithm>
#include <sdbus-c++/IProxy.h>

using namespace nm_dbus;

namespace {

  constexpr Logger kLog("network");

  const char* updateError(std::string_view name) {
    namespace wire = pollen::desktop::ipc::network;
    if (pollen::ipc::authorizationDenied(name)) {
      return wire::denied;
    }
    if (name == "org.freedesktop.NetworkManager.Settings.VersionIdMismatch") {
      return wire::stale;
    }
    // A missing reply doesn't cancel the write in NetworkManager.
    if (name == "org.freedesktop.DBus.Error.NoReply" || name == "org.freedesktop.DBus.Error.Timeout") {
      return wire::unconfirmed;
    }
    return wire::failed;
  }

  struct SavedConnectionsState {
    NmSavedConnections::Snapshot snapshot;
    int pending = 0;
  };

  // captured via shared_ptr; lives until the last D-Bus reply lands.
  struct ForgetOp {
    std::string ssid;
    std::unique_ptr<sdbus::IProxy> settings;
    std::vector<std::unique_ptr<sdbus::IProxy>> targets;
    int matched = 0;
    int removed = 0;
    int failed = 0;
    int pendingGetSettings = 0;
    int pendingDeletes = 0;
    bool listingDone = false;
    std::function<void()> onComplete;
  };

  // SSID of a client Wi-Fi profile. Access-point (hotspot) profiles return false: their SSID is
  // not a network this device can join, so they are neither listed as saved nor forgotten.
  bool
  clientSsidFromSettings(const std::map<std::string, std::map<std::string, sdbus::Variant>>& cfg, std::string& out) {
    auto wifiIt = cfg.find("802-11-wireless");
    if (wifiIt == cfg.end()) {
      return false;
    }
    if (auto modeIt = wifiIt->second.find("mode"); modeIt != wifiIt->second.end()) {
      try {
        if (modeIt->second.get<std::string>() == kNmWifiModeAp) {
          return false;
        }
      } catch (const sdbus::Error&) {
      }
    }
    auto ssidIt = wifiIt->second.find("ssid");
    if (ssidIt == wifiIt->second.end()) {
      return false;
    }
    try {
      const auto bytes = ssidIt->second.get<std::vector<std::uint8_t>>();
      out.assign(bytes.begin(), bytes.end());
      return true;
    } catch (const sdbus::Error&) {
      return false;
    }
  }

  void maybeFinishForget(const std::shared_ptr<ForgetOp>& op) {
    if (op->listingDone && op->pendingGetSettings == 0 && op->pendingDeletes == 0) {
      kLog.info(
          "forgetSsid ssid=\"{}\" matched={} removed={} failed={}", op->ssid, op->matched, op->removed, op->failed
      );
      if (op->onComplete) {
        op->onComplete();
      }
    }
  }
} // namespace

NmSavedConnections::NmSavedConnections(SystemBus& bus) : m_bus(bus) {}

void NmSavedConnections::clear() {
  m_lifetimeToken = std::make_shared<int>(0);
  m_snapshot = {};
}

void NmSavedConnections::forget(const std::string& ssid, const std::function<void()>& onComplete) {
  auto op = std::make_shared<ForgetOp>();
  op->ssid = ssid;
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  op->onComplete = [lifetimeToken, onComplete] {
    if (!lifetimeToken.expired()) {
      onComplete();
    }
  };

  try {
    op->settings = sdbus::createProxy(m_bus.connection(), kNmBusName, kNmSettingsObjectPath);
  } catch (const sdbus::Error& e) {
    kLog.warn("forgetSsid: settings proxy failed ssid=\"{}\": {}", ssid, e.what());
    onComplete();
    return;
  }

  auto& bus = m_bus;
  op->settings->callMethodAsync("ListConnections")
      .onInterface(kNmSettingsInterface)
      .uponReplyInvoke([op, &bus](std::optional<sdbus::Error> err, const std::vector<sdbus::ObjectPath>& paths) {
        if (err.has_value()) {
          kLog.warn("forgetSsid: ListConnections failed ssid=\"{}\": {}", op->ssid, err->what());
          op->listingDone = true;
          maybeFinishForget(op);
          return;
        }
        for (const auto& connectionPath : paths) {
          std::unique_ptr<sdbus::IProxy> conn;
          try {
            conn = sdbus::createProxy(bus.connection(), kNmBusName, connectionPath);
          } catch (const sdbus::Error& e) {
            kLog.debug("forgetSsid: proxy failed for {}: {}", std::string(connectionPath), e.what());
            continue;
          }
          auto* connRaw = conn.get();
          op->targets.push_back(std::move(conn));
          ++op->pendingGetSettings;
          const std::string& pathStr{connectionPath};
          // Avoid GCC's false uninitialized-error warning across sdbus-c++'s inlined moves.
          connRaw->callMethodAsync("GetSettings")
              .onInterface(kNmSettingsConnectionInterface)
              .uponReplyInvoke([op, connRaw, pathStr] [[gnu::noinline]] (
                                   std::optional<sdbus::Error> getErr,
                                   const std::map<std::string, std::map<std::string, sdbus::Variant>>& cfg
                               ) {
                --op->pendingGetSettings;
                if (getErr.has_value()) {
                  kLog.debug("forgetSsid: GetSettings failed for {}: {}", pathStr, getErr->what());
                  maybeFinishForget(op);
                  return;
                }
                std::string foundSsid;
                if (!clientSsidFromSettings(cfg, foundSsid) || foundSsid != op->ssid) {
                  maybeFinishForget(op);
                  return;
                }
                ++op->matched;
                ++op->pendingDeletes;
                pollen::dbus::interactiveCall(*connRaw, kNmSettingsConnectionInterface, "Delete")
                    .uponReplyInvoke([op, pathStr](std::optional<sdbus::Error> delErr) {
                      --op->pendingDeletes;
                      if (delErr.has_value()) {
                        // Common cause: system-owned profile + no polkit agent
                        // running, so Delete is denied. Surface the real error
                        // name — otherwise indistinguishable from "nothing happened".
                        ++op->failed;
                        kLog.warn(
                            "forgetSsid: Delete refused for {} ssid=\"{}\": {}", pathStr, op->ssid, delErr->what()
                        );
                      } else {
                        ++op->removed;
                      }
                      maybeFinishForget(op);
                    });
                maybeFinishForget(op);
              });
        }
        op->listingDone = true;
        maybeFinishForget(op);
      });
}

void NmSavedConnections::refresh(const std::function<void()>& onComplete) {
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    auto settings =
        std::shared_ptr<sdbus::IProxy>(sdbus::createProxy(m_bus.connection(), kNmBusName, kNmSettingsObjectPath));
    settings->callMethodAsync("ListConnections")
        .onInterface(kNmSettingsInterface)
        .uponReplyInvoke([this, lifetimeToken, settings, onComplete](
                             std::optional<sdbus::Error> err, const std::vector<sdbus::ObjectPath>& connectionPaths
                         ) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.debug("refreshSavedConnections ListConnections failed: {}", err->what());
            onComplete();
            return;
          }

          if (connectionPaths.empty()) {
            m_snapshot = {};
            onComplete();
            return;
          }

          auto savedState = std::make_shared<SavedConnectionsState>();
          savedState->pending = static_cast<int>(connectionPaths.size());

          auto finishOne = [this, savedState, onComplete] {
            if (--savedState->pending == 0) {
              finish(std::move(savedState->snapshot), onComplete);
            }
          };

          for (const auto& connectionPath : connectionPaths) {
            try {
              auto connection =
                  std::shared_ptr<sdbus::IProxy>(sdbus::createProxy(m_bus.connection(), kNmBusName, connectionPath));
              connection->callMethodAsync("GetAll")
                  .onInterface(kPropertiesInterface)
                  .withArguments(kNmSettingsConnectionInterface)
                  .uponReplyInvoke([this, lifetimeToken, connection, savedState, connectionPath, onComplete,
                                    finishOne](
                                       std::optional<sdbus::Error>
                                           metaErr, // NOLINT(performance-unnecessary-value-param)
                                       VariantMap metaProps
                                   ) {
                    if (lifetimeToken.expired()) {
                      return;
                    }
                    std::uint32_t flags = 0;
                    std::uint64_t version = 0;
                    std::string filename;
                    if (!metaErr.has_value()) {
                      if (auto it = metaProps.find("VersionId"); it != metaProps.end()) {
                        try {
                          version = it->second.get<std::uint64_t>();
                        } catch (const sdbus::Error& e) {
                          kLog.debug("Invalid saved profile version: {}", e.what());
                        }
                      }
                      if (auto it = metaProps.find("Flags"); it != metaProps.end()) {
                        try {
                          flags = it->second.get<std::uint32_t>();
                        } catch (const sdbus::Error&) {
                        }
                      }
                      if (auto it = metaProps.find("Filename"); it != metaProps.end()) {
                        try {
                          filename = it->second.get<std::string>();
                        } catch (const sdbus::Error&) {
                        }
                      }
                    }
                    if (metaErr.has_value() || ((flags & kNmSettingsConnectionFlagUnsaved) != 0U && filename.empty())) {
                      finishOne();
                      return;
                    }
                    try {
                      connection->callMethodAsync("GetSettings")
                          .onInterface(kNmSettingsConnectionInterface)
                          .uponReplyInvoke([this, lifetimeToken, connection, savedState, connectionPath, version,
                                            onComplete](
                                               std::optional<sdbus::Error>
                                                   settingsErr, // NOLINT(performance-unnecessary-value-param)

                                               std::map<std::string, std::map<std::string, sdbus::Variant>> cfg
                                           ) {
                            if (lifetimeToken.expired()) {
                              return;
                            }
                            if (!settingsErr.has_value()) {
                              if (auto profile = nm_profile::read(cfg, version)) {
                                savedState->snapshot.profiles.emplace(profile->uuid, Saved{connectionPath, *profile});
                              }
                              auto connIt = cfg.find("connection");
                              if (connIt != cfg.end()) {
                                auto typeIt = connIt->second.find("type");
                                if (typeIt != connIt->second.end()) {
                                  try {
                                    const auto type = typeIt->second.get<std::string>();
                                    if (type == kNmWiredConnectionType) {
                                      savedState->snapshot.wired.emplace_back(connectionPath);
                                    } else if (type == kNmCellularConnectionType) {
                                      savedState->snapshot.cellular.emplace_back(connectionPath);
                                    }
                                  } catch (const sdbus::Error&) {
                                  }
                                }
                              }

                              if (std::string ssid; clientSsidFromSettings(cfg, ssid) && !ssid.empty()) {
                                std::int32_t priority = 0; // NM omits the default from GetSettings
                                if (connIt != cfg.end()) {
                                  if (auto prioIt = connIt->second.find("autoconnect-priority");
                                      prioIt != connIt->second.end()) {
                                    try {
                                      priority = prioIt->second.get<std::int32_t>();
                                    } catch (const sdbus::Error&) {
                                    }
                                  }
                                }
                                const bool first = !savedState->snapshot.wifi.contains(ssid);
                                auto& entry = savedState->snapshot.wifi[ssid];
                                entry.priority = first ? priority : std::max(entry.priority, priority);
                                entry.paths.emplace_back(connectionPath);
                              }
                            }
                            if (--savedState->pending == 0) {
                              finish(std::move(savedState->snapshot), onComplete);
                            }
                          });
                    } catch (const sdbus::Error&) {
                      finishOne();
                    }
                  });
            } catch (const sdbus::Error&) {
              finishOne();
            }
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("refreshSavedConnections: {}", e.what());
    onComplete();
  }
}

void NmSavedConnections::finish(Snapshot next, const std::function<void()>& onComplete) {
  // Reply order is random; sorted paths keep unchanged profiles comparing equal across refreshes.
  for (auto& [ssid, entry] : next.wifi) {
    std::ranges::sort(entry.paths);
  }
  std::ranges::sort(next.wired);
  next.wired.erase(std::ranges::unique(next.wired).begin(), next.wired.end());
  std::ranges::sort(next.cellular);
  next.cellular.erase(std::ranges::unique(next.cellular).begin(), next.cellular.end());
  m_snapshot = std::move(next);
  onComplete();
}

void NmSavedConnections::persistToDisk(
    const std::string& connectionPath, const std::string& ssid, const std::function<void()>& onDone
) {
  if (connectionPath.empty() || connectionPath == "/") {
    return;
  }
  try {
    auto connection = std::shared_ptr<sdbus::IProxy>(
        sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{connectionPath})
    );
    const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
    const ConnectionSettings settings;
    const VariantMap args;
    pollen::dbus::interactiveCall(*connection, kNmSettingsConnectionInterface, "Update2")
        .withArguments(settings, k_nmSettingsUpdate2FlagToDisk, args)
        .uponReplyInvoke([onDone, lifetimeToken, connection, connectionPath,
                          ssid](std::optional<sdbus::Error> err, const VariantMap& /*result*/) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.warn("persist connection failed ssid={} conn={}: {}", ssid, connectionPath, err->what());
          } else {
            kLog.info("persisted connection ssid={} conn={}", ssid, connectionPath);
          }
          onDone();
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("persist connection dispatch failed ssid={} conn={}: {}", ssid, connectionPath, e.what());
  }
}

void NmSavedConnections::setPriority(
    const std::string& ssid, std::int32_t priority, const std::function<void()>& onDone
) {
  const auto saved = m_snapshot.wifi.find(ssid);
  if (saved == m_snapshot.wifi.end()) {
    return;
  }
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  for (const auto& connectionPath : saved->second.paths) {
    try {
      auto connection = std::shared_ptr<sdbus::IProxy>(
          sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{connectionPath})
      );
      connection->callMethodAsync("GetSettings")
          .onInterface(kNmSettingsConnectionInterface)
          .uponReplyInvoke([onDone, lifetimeToken, connection, connectionPath, ssid, priority](
                               std::optional<sdbus::Error> err, // NOLINT(performance-unnecessary-value-param)
                               ConnectionSettings cfg
                           ) {
            if (lifetimeToken.expired()) {
              return;
            }
            if (err.has_value()) {
              kLog.warn("set priority: GetSettings failed ssid={} conn={}: {}", ssid, connectionPath, err->what());
              onDone();
              return;
            }
            cfg["connection"]["autoconnect-priority"] = sdbus::Variant{priority};
            try {
              pollen::dbus::interactiveCall(*connection, kNmSettingsConnectionInterface, "Update2")
                  .withArguments(cfg, k_nmSettingsUpdate2FlagToDisk, VariantMap{})
                  .uponReplyInvoke([onDone, lifetimeToken, connection, connectionPath, ssid,
                                    priority](std::optional<sdbus::Error> updateErr, const VariantMap& /*result*/) {
                    if (lifetimeToken.expired()) {
                      return;
                    }
                    if (updateErr.has_value()) {
                      kLog.warn("set priority failed ssid={} conn={}: {}", ssid, connectionPath, updateErr->what());
                    } else {
                      kLog.info("set priority ssid={} conn={} priority={}", ssid, connectionPath, priority);
                    }
                    onDone();
                  });
            } catch (const sdbus::Error& e) {
              kLog.warn("set priority dispatch failed ssid={} conn={}: {}", ssid, connectionPath, e.what());
            }
          });
    } catch (const sdbus::Error& e) {
      kLog.warn("set priority: GetSettings dispatch failed ssid={} conn={}: {}", ssid, connectionPath, e.what());
    }
  }
}

void NmSavedConnections::deleteUnsaved(
    const std::string& connectionPath, const std::string& ssid, const std::function<void()>& onDone
) {
  if (connectionPath.empty() || connectionPath == "/") {
    return;
  }
  try {
    auto connection = std::shared_ptr<sdbus::IProxy>(
        sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{connectionPath})
    );
    const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
    pollen::dbus::interactiveCall(*connection, kNmSettingsConnectionInterface, "Delete")
        .uponReplyInvoke([onDone, lifetimeToken, connection, connectionPath, ssid](std::optional<sdbus::Error> err) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.warn("delete unsaved connection failed ssid={} conn={}: {}", ssid, connectionPath, err->what());
          } else {
            kLog.info("deleted unsaved connection ssid={} conn={}", ssid, connectionPath);
          }
          onDone();
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("delete unsaved connection dispatch failed ssid={} conn={}: {}", ssid, connectionPath, e.what());
  }
}

void NmSavedConnections::update(
    const Saved& saved, const pollen::desktop::ipc::network::Profile& changes,
    const std::function<void(std::string)>& complete
) {
  namespace wire = pollen::desktop::ipc::network;
  const std::weak_ptr<int> lifetime = m_lifetimeToken;
  try {
    auto proxy = std::shared_ptr<sdbus::IProxy>(
        sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{saved.path})
    );
    proxy->callMethodAsync("GetSettings")
        .onInterface(kNmSettingsConnectionInterface)
        .uponReplyInvoke([proxy, lifetime, original = saved.profile, changes,
                          complete](
                             std::optional<sdbus::Error> error, // NOLINT(performance-unnecessary-value-param)
                             ConnectionSettings settings
                         ) {
          if (lifetime.expired()) {
            return;
          }
          if (error) {
            complete(pollen::ipc::authorizationDenied(error->getName()) ? wire::denied : wire::failed);
            return;
          }
          // Always patch a fresh GetSettings response, never accept a replacement dictionary over IPC.
          if (nm_profile::read(settings, original.version) != original) {
            complete(wire::stale);
            return;
          }
          try {
            if (!nm_profile::apply(settings, original, changes)) {
              complete(wire::failed);
              return;
            }
            VariantMap args;
            if (original.version != 0) {
              args["version-id"] = sdbus::Variant{original.version};
            }
            pollen::dbus::interactiveCall(*proxy, kNmSettingsConnectionInterface, "Update2")
                .withArguments(settings, k_nmSettingsUpdate2FlagToDisk, args)
                .uponReplyInvoke([proxy, lifetime, complete](std::optional<sdbus::Error> err, const VariantMap&) {
                  if (!lifetime.expired()) {
                    if (err) {
                      kLog.warn("Saved connection update failed: {}", err->getName().c_str());
                    }
                    complete(err ? updateError(err->getName()) : wire::saved);
                  }
                });
          } catch (const sdbus::Error& e) {
            kLog.warn("Could not dispatch saved connection update: {}", e.what());
            complete(wire::failed);
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("Could not read saved connection: {}", e.what());
    complete(wire::failed);
  }
}
