#pragma once

#include <map>
#include <string>

namespace pollen::desktop::ipc::qt {
  inline constexpr char key[] = "qt_color_scheme";
  inline constexpr char widgetStyleKey[] = "qt_widget_style";
  inline constexpr char generatedId[] = "pollen-theme";

  using Choices = std::map<std::string, std::string, std::less<>>;

  struct Catalog {
    Choices schemes;
    std::string current;
    bool overridden = false;
    bool failed = false;
    bool changedExternally = false;
    Choices widgetStyles;
    std::string styleOverride;
    bool operator==(const Catalog&) const = default;
  };
} // namespace pollen::desktop::ipc::qt
