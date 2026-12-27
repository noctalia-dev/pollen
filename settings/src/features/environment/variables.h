#pragma once

#include "catalog/catalog.h"

#include <algorithm>

namespace pollen::environment {
  // Match Umbriel's [environment] keys before submitting the override.
  inline const char* nameError(std::string_view name) {
    constexpr std::string_view characters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789";
    if (name.empty()
        || (name.front() >= '0' && name.front() <= '9')
        || name.find_first_not_of(characters) != name.npos) {
      return "settings.environment.invalid-name";
    }
    constexpr std::string_view reserved[] = {
        "WAYLAND_DISPLAY",     "WAYLAND_SOCKET",         "DISPLAY",
        "UMBRIEL_SOCKET",      "LIBEI_SOCKET",           "XDG_CURRENT_DESKTOP",
        "XDG_SESSION_DESKTOP", "XDG_SESSION_TYPE",       "UMBRIEL_DINIT_READY_FD",
        "UMBRIEL_DESKTOP_ID",  "UMBRIEL_DESKTOP_CONFIG", "UMBRIEL_DEFAULT_CONFIG",
    };
    return std::ranges::contains(reserved, name) ? "settings.environment.reserved" : nullptr;
  }

  inline bool valid(const VariableMap& variables) {
    return std::ranges::all_of(variables, [](const auto& entry) {
      return !nameError(entry.first) && !entry.second.contains('\0');
    });
  }
} // namespace pollen::environment
