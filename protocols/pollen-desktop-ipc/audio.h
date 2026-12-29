#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace pollen::desktop::ipc::audio {

  inline constexpr auto tab = "audio";
  inline constexpr std::string_view output = "output";
  inline constexpr std::string_view input = "input";

  struct Device {
    std::uint32_t id = 0;
    std::string name;
    std::string label;
    bool available = true;

    bool operator==(const Device&) const = default;
  };

  enum class Speakers : std::uint8_t { Other, Mono, Stereo };

  struct Choice {
    std::int32_t index;
    std::string name;
    std::string label;

    bool operator==(const Choice&) const = default;
  };

  struct Choices {
    std::int32_t active = -1;
    std::vector<Choice> options;

    bool operator==(const Choices&) const = default;
  };

  // A card can outlive every input and output it exposes (the Off profile).
  struct Card {
    std::uint64_t serial = 0;
    std::string name;
    std::string label;
    Choices profiles;

    bool operator==(const Card&) const = default;
  };

  struct Endpoint {
    std::vector<Device> devices;
    std::uint32_t defaultId = 0;
    std::uint64_t serial = 0;
    Speakers speakers = Speakers::Other;
    int balance = 0;
    bool muted = false;
    std::vector<std::string> presets;
    std::string activePreset;
    Choices ports;

    bool operator==(const Endpoint&) const = default;
  };

  struct Status {
    Endpoint output;
    Endpoint input;
    std::vector<Card> cards;
    int systemSounds = -1; // Percent, or -1 when WirePlumber does not provide it.

    bool operator==(const Status&) const = default;
  };

  struct Select {};
  struct Balance {
    int percent;
  };
  using Change = std::variant<Select, Balance>;

  struct Request {
    bool input;
    std::uint32_t id;
    std::string name;
    Change change;
  };

  enum class Selector : std::uint8_t { Port, Profile };

  struct HardwareChange {
    Selector selector;
    std::uint64_t serial; // Node for a port, card for a profile.
    std::int32_t index;
    std::string name;
  };

  struct SystemSounds {
    int percent;
  };

  using Action = std::variant<Request, HardwareChange, SystemSounds>;

} // namespace pollen::desktop::ipc::audio
