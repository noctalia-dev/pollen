#pragma once

#include <functional>
#include <optional>
#include <sdbus-c++/sdbus-c++.h>
#include <string>
#include <vector>

class SessionBus;

namespace tray {

  // Bus names worth probing for an item registered by object path only: names matching a path hint
  // first, then unique names, capped at 16.
  [[nodiscard]] std::vector<std::string>
  pathOnlyCandidates(const std::vector<std::string>& names, const std::vector<std::string>& hints);

  // Finds which connection serves org.kde.StatusNotifierItem at `objectPath` by listing bus names and
  // probing candidates one at a time. `done` runs once with the owner, or nullopt when none answers.
  // Callbacks capture no owner guard: the caller must outlive the probe (TrayService is app-lifetime).
  void resolvePathOnlyOwner(
      SessionBus& bus, sdbus::IProxy& dbus, const std::string& objectPath,
      std::function<void(std::optional<std::string>)> done
  );

} // namespace tray
