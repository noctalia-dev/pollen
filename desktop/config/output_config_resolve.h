#pragma once

#include "config/config_types.h"

struct WaylandOutput;

namespace pollen::desktop::config {

  void applyBarMonitorOverride(BarConfig& resolved, const BarMonitorOverride& ovr);

  // Applies the first `[bar.<name>.monitor.*]` / `[dock.monitor.*]` override matching `output`.
  [[nodiscard]] BarConfig resolveForOutput(const BarConfig& base, const WaylandOutput& output);
  [[nodiscard]] DockConfig resolveForOutput(const DockConfig& base, const WaylandOutput& output);

} // namespace pollen::desktop::config
