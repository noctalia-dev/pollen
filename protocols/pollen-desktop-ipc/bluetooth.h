#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::ipc::bluetooth {
  inline constexpr auto page = "bluetooth";
  inline constexpr auto preferredAdapter = "preferred_adapter";

  inline bool validName(std::string_view name) {
    return name.size() <= 248
        && name.find_first_not_of(' ') != std::string_view::npos
        && std::ranges::none_of(name, [](unsigned char ch) { return ch < 32 || ch == 127; });
  }

  inline const auto adapterSetting = std::string(page) + "." + preferredAdapter;

  struct Adapter {
    std::string address, name;
    bool operator==(const Adapter&) const = default;
  };

  struct Device {
    std::string address, name, glyph;
    bool trusted = false;
    bool operator==(const Device&) const = default;
  };

  struct Status {
    std::vector<Adapter> adapters;
    std::string active;
    bool powered = false, discoverable = false;
    std::vector<Device> devices;
    bool operator==(const Status&) const = default;
  };

  enum class Action { Invalid, Show, Hide, RenameAdapter, RenameDevice, Trust, Untrust, Forget };

  struct Request {
    Action action = Action::Invalid;
    std::string adapter, device, name;
  };
} // namespace pollen::desktop::ipc::bluetooth
