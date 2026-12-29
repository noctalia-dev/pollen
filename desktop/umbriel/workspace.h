#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace umbriel {
  enum class Layout { Scrolling, Dwindle, Master, Stacking };
  inline constexpr std::array layouts{Layout::Scrolling, Layout::Dwindle, Layout::Master, Layout::Stacking};
  std::string_view layoutName(Layout layout);
} // namespace umbriel

struct Workspace {
  std::string id;
  std::string name;
  std::uint32_t index = 0;
  bool active = false;
  bool urgent = false;
  bool occupied = false;
  bool focused = false;
  bool named = false;
  std::optional<umbriel::Layout> layout;

  bool operator==(const Workspace&) const = default;
};
