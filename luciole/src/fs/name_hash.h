#pragma once

#include <cstddef>
#include <functional>
#include <string_view>

namespace luciole {
  // Looks names up in string-keyed tables without building a std::string.
  struct NameHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view name) const { return std::hash<std::string_view>{}(name); }
  };
} // namespace luciole
