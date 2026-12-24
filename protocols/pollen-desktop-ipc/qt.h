#pragma once

#include <map>
#include <string>

namespace pollen::desktop::ipc::qt {
  inline constexpr char key[] = "qt_color_scheme";
  inline constexpr char generatedId[] = "pollen-theme";

  struct Catalog {
    std::map<std::string, std::string, std::less<>> schemes;
    std::string current;
    bool overridden = false;
    bool failed = false;
    bool changedExternally = false;
    bool operator==(const Catalog&) const = default;
  };
} // namespace pollen::desktop::ipc::qt
