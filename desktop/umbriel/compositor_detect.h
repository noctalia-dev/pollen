#pragma once

#include <cstdint>
#include <string_view>

namespace compositors {

  enum class CompositorKind : std::uint8_t {
    Unknown = 0,
    Niri = 1,
    Hyprland = 2,
    Sway = 3,
    Mango = 4,
    Labwc = 5,
    Dwl = 6,
    Kde = 7,
    Umbriel = 8,
  };

  // Detected once per process from env vars. Cached after the first call.
  CompositorKind detect();

  // Human-readable name (e.g. for diagnostics / hardware info). "Unknown" for unrecognized.
  std::string_view name(CompositorKind kind);

  // Stable lowercase identifier exposed to plugins ("umbriel", "niri", "hyprland", ...). "unknown" for unrecognized.
  std::string_view id(CompositorKind kind);

  // Concatenated XDG_CURRENT_DESKTOP:XDG_SESSION_DESKTOP:DESKTOP_SESSION env hint for diagnostics.
  std::string_view envHint();

  inline bool isUmbriel() { return detect() == CompositorKind::Umbriel; }

} // namespace compositors
