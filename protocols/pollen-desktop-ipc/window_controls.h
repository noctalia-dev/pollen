#pragma once

#include <string>

namespace pollen::desktop::ipc::windowControls {
  inline constexpr char key[] = "settings_window_controls";
  inline std::string id() { return std::string("shell.") + key; }
} // namespace pollen::desktop::ipc::windowControls
