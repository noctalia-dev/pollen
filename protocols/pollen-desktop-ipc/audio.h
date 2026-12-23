#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace pollen::desktop::ipc::audio {

  inline constexpr std::string_view output = "output";
  inline constexpr std::string_view input = "input";

  struct Device {
    std::uint32_t id = 0;
    std::string name;
    std::string label;
    bool available = true;

    bool operator==(const Device&) const = default;
  };

  struct Endpoint {
    std::vector<Device> devices;
    std::uint32_t defaultId = 0;
    int volume = 0;
    bool muted = false;
    std::vector<std::string> presets;
    std::string activePreset;

    bool operator==(const Endpoint&) const = default;
  };

  struct Status {
    Endpoint output;
    Endpoint input;
    int maxVolume = 100;

    bool operator==(const Status&) const = default;
  };

  struct Select {};
  struct Volume {
    int percent;
  };
  struct Mute {
    bool muted;
  };
  using Change = std::variant<Select, Volume, Mute>;

  struct Request {
    bool input;
    std::uint32_t id;
    std::string name;
    Change change;
  };

} // namespace pollen::desktop::ipc::audio
