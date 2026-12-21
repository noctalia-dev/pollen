#pragma once

#include <string_view>

namespace pollen::desktop::ipc {
  template <typename T> struct EnumOption {
    T value;
    std::string_view key;
    std::string_view labelKey;
  };
} // namespace pollen::desktop::ipc
