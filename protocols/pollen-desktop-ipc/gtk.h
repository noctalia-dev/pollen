#pragma once

#include <map>
#include <string>

namespace pollen::desktop::ipc::gtk {
  inline constexpr char key[] = "gtk_theme";
  inline constexpr char systemIconTheme[] = "system_icon_theme";

  struct PointerChanges {
    bool theme = false;
    bool size = false;
  };

  struct Support {
    bool gtk3 = false;
    bool gtk4 = false;
    bool operator==(const Support&) const = default;
  };

  struct Catalog {
    std::map<std::string, Support, std::less<>> themes;
    std::string current;
    bool writable = false;
    bool changedExternally = false;
    bool failed = false;
    bool operator==(const Catalog&) const = default;
  };
} // namespace pollen::desktop::ipc::gtk
