#pragma once

#include "pollen-desktop-ipc/network.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class SystemBus;

// NetworkManager saved connection profiles: the cached Wi-Fi/wired/cellular snapshot and the
// operations that change saved profiles (forget, priority, persist, delete unsaved).
// Completion callbacks are dropped once this object is destroyed.
class NmSavedConnections {
public:
  struct Wifi {
    std::int32_t priority = 0;      // highest connection.autoconnect-priority among this SSID's profiles
    std::vector<std::string> paths; // settings connection object paths, sorted
    bool operator==(const Wifi&) const = default;
  };

  struct Saved {
    std::string path;
    pollen::desktop::ipc::network::Profile profile;
    bool operator==(const Saved&) const = default;
  };

  struct Snapshot {
    std::map<std::string, Saved> profiles; // UUID, including Wi-Fi networks out of range.
    std::map<std::string, Wifi> wifi;      // keyed by SSID
    std::vector<std::string> wired;        // sorted, unique
    std::vector<std::string> cellular;
    bool operator==(const Snapshot&) const = default;
  };

  explicit NmSavedConnections(SystemBus& bus);

  [[nodiscard]] const Snapshot& snapshot() const noexcept { return m_snapshot; }
  void clear();
  void update(
      const Saved& saved, const pollen::desktop::ipc::network::Profile& changes,
      const std::function<void(std::string)>& complete
  );

  void refresh(const std::function<void()>& onComplete);
  // Deletes every client Wi-Fi profile whose SSID matches.
  void forget(const std::string& ssid, const std::function<void()>& onComplete);
  void setPriority(const std::string& ssid, std::int32_t priority, const std::function<void()>& onDone);
  void persistToDisk(const std::string& connectionPath, const std::string& ssid, const std::function<void()>& onDone);
  void deleteUnsaved(const std::string& connectionPath, const std::string& ssid, const std::function<void()>& onDone);

private:
  void finish(Snapshot next, const std::function<void()>& onComplete);

  SystemBus& m_bus;
  Snapshot m_snapshot;
  std::shared_ptr<int> m_lifetimeToken = std::make_shared<int>(0);
};
