#include "theme/kde_color_notify.h"

#include <cstdint>
#include <map>
#include <sdbus-c++/sdbus-c++.h>
#include <string_view>
#include <vector>

namespace pollen::desktop::theme {
  std::string notifyKdeColorSchemeChanged() {
    try {
      auto connection = sdbus::createSessionBusConnection();
      auto config = sdbus::createObject(*connection, sdbus::ObjectPath{"/kdeglobals"});
      auto settings = sdbus::createObject(*connection, sdbus::ObjectPath{"/KGlobalSettings"});

      // KConfigWatcher expects a{saay}, with no NUL in the key. Invalidate the
      // scheme before the palette event, even when a template kept the same ID.
      constexpr std::string_view key = "ColorScheme";
      using Key = std::vector<std::uint8_t>;
      const std::map<std::string, std::vector<Key>> changes{{"General", {Key(key.begin(), key.end())}}};
      config->emitSignal("ConfigChanged").onInterface("org.kde.kconfig.notify").withArguments(changes);
      settings->emitSignal("notifyChange")
          .onInterface("org.kde.KGlobalSettings")
          .withArguments(std::int32_t{0}, std::int32_t{0});
    } catch (const sdbus::Error& error) {
      return error.what();
    }
    return {};
  }
} // namespace pollen::desktop::theme
