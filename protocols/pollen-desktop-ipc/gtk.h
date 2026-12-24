#pragma once

#include <map>
#include <string>

namespace pollen::desktop::ipc::gtk {
  inline constexpr char key[] = "gtk_theme";

  struct Support {
    bool gtk3 = false;
    bool gtk4 = false;
    bool operator==(const Support&) const = default;
  };

  struct Catalog {
    std::map<std::string, Support, std::less<>> themes;
    bool writable = false;
    bool changedExternally = false;
    bool failed = false;
    bool operator==(const Catalog&) const = default;
  };
} // namespace pollen::desktop::ipc::gtk
