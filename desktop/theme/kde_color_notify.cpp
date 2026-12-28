#include "theme/kde_color_notify.h"

#include <cstdint>
#include <map>
#include <sdbus-c++/sdbus-c++.h>
#include <string_view>
#include <vector>

namespace pollen::desktop::theme {
  std::string notifyKdeAppearanceChanged(KdeChanges changed) {
    try {
      auto connection = sdbus::createSessionBusConnection();
      auto config = sdbus::createObject(*connection, sdbus::ObjectPath{"/kdeglobals"});
      // KConfigWatcher expects a{saay}, with no NUL in the key. Invalidate
      // changed keys before sending the corresponding refresh events.
      using Key = std::vector<std::uint8_t>;
      std::map<std::string, std::vector<Key>> changes;
      if (changed.colors) {
        constexpr std::string_view key = "ColorScheme";
        changes["General"].emplace_back(key.begin(), key.end());
      }
      if (changed.fonts) {
        for (const std::string_view key : {"font", "fixed"}) {
          changes["General"].emplace_back(key.begin(), key.end());
        }
      }
      if (changed.icons) {
        constexpr std::string_view key = "Theme";
        changes["Icons"].emplace_back(key.begin(), key.end());
      }
      config->emitSignal("ConfigChanged").onInterface("org.kde.kconfig.notify").withArguments(changes);
      if (changed.colors) {
        auto settings = sdbus::createObject(*connection, sdbus::ObjectPath{"/KGlobalSettings"});
        settings->emitSignal("notifyChange")
            .onInterface("org.kde.KGlobalSettings")
            .withArguments(std::int32_t{0}, std::int32_t{0});
      }
      if (changed.fonts) {
        auto platform = sdbus::createObject(*connection, sdbus::ObjectPath{"/KDEPlatformTheme"});
        platform->emitSignal("refreshFonts").onInterface("org.kde.KDEPlatformTheme");
      }
      if (changed.icons) {
        auto loader = sdbus::createObject(*connection, sdbus::ObjectPath{"/KIconLoader"});
        // KIconLoader has six groups, from Desktop through Dialog.
        for (std::int32_t group = 0; group < 6; ++group) {
          loader->emitSignal("iconChanged").onInterface("org.kde.KIconLoader").withArguments(group);
        }
      }
    } catch (const sdbus::Error& error) {
      return error.what();
    }
    return {};
  }
} // namespace pollen::desktop::theme
