#pragma once

#include "config/config_types.h"

struct WaylandOutput;

namespace noctalia::config {

  // Applies the first `[bar.<name>.monitor.*]` / `[dock.monitor.*]` override matching `output`.
  [[nodiscard]] BarConfig resolveForOutput(const BarConfig& base, const WaylandOutput& output);
  [[nodiscard]] DockConfig resolveForOutput(const DockConfig& base, const WaylandOutput& output);

} // namespace noctalia::config
