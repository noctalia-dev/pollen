#pragma once

#include "pollen-desktop-ipc/keybinds.h"

#include <array>
#include <span>
#include <utility>
#include <vector>

struct KeybindsConfig {
  std::array<std::vector<KeyChord>, kKeybindActionCount> bindings;

  std::span<const KeyChord> effective(KeybindAction action) const {
    const auto& configured = bindings[std::to_underlying(action)];
    return configured.empty() ? pollen::desktop::ipc::keybinds::defaultKeybindSet(action) : std::span(configured);
  }

  bool operator==(const KeybindsConfig&) const = default;
};
