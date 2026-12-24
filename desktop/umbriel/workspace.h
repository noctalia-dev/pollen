#pragma once

#include <cstdint>
#include <string>

struct Workspace {
  std::string id;
  std::string name;
  std::uint32_t index = 0;
  bool active = false;
  bool urgent = false;
  bool occupied = false;
  bool focused = false;

  bool operator==(const Workspace&) const = default;
};
