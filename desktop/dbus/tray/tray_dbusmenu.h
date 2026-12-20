#pragma once

#include "dbus/tray/tray_service.h"

#include <cstdint>
#include <map>
#include <sdbus-c++/Types.h>
#include <string>
#include <vector>

// Stateless decoding of com.canonical.dbusmenu layouts and item properties.
namespace tray {

  using DbusMenuLayout =
      sdbus::Struct<std::int32_t, std::map<std::string, sdbus::Variant>, std::vector<sdbus::Variant>>;
  using DbusMenuItemProperties = sdbus::Struct<std::int32_t, std::map<std::string, sdbus::Variant>>;

  // Applies dbusmenu properties to `out`. `resetMissing` resets absent properties to defaults;
  // `removed` lists properties an ItemsPropertiesUpdated signal dropped.
  void applyMenuEntryProperties(
      TrayMenuEntry& out, const std::map<std::string, sdbus::Variant>& props, bool resetMissing = false,
      const std::vector<std::string>& removed = {}
  );
  [[nodiscard]] TrayMenuEntry decodeMenuEntry(const DbusMenuLayout& entryLayout);
  [[nodiscard]] bool displayableMenuEntry(const TrayMenuEntry& entry);
  [[nodiscard]] const std::vector<std::string>& requestedMenuProperties();
  [[nodiscard]] std::vector<std::int32_t> childIdsFromLayoutProperties(const DbusMenuLayout& layout);

} // namespace tray
