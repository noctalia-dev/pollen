#pragma once

#include <array>
#include <string_view>

namespace pollen::desktop::theme {
  inline constexpr std::array<std::string_view, 10> kBuiltinPaletteNames{
      "Ayu", "Catppuccin", "Dracula", "Eldritch", "Gruvbox", "Kanagawa", "Nord", "Pollen", "Rosé Pine", "Tokyo-Night",
  };
} // namespace pollen::desktop::theme
