#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pollen::desktop::ipc::community {
  enum class State : std::uint8_t { Failed, Loading, Offline, Ready };

  // Hex colors that stand for a palette in a list.
  struct Preview {
    std::string surface;
    std::vector<std::string> accents;
    bool operator==(const Preview&) const = default;
  };

  struct Palette {
    std::string name;
    std::string family; // Shared by variants of one palette. Can be empty.
    Preview dark, light;
    bool operator==(const Palette&) const = default;
  };

  struct Catalog {
    State state = State::Failed;
    std::vector<Palette> palettes; // Sorted by name. Empty unless the state is Ready.
    bool operator==(const Catalog&) const = default;
  };
} // namespace pollen::desktop::ipc::community
