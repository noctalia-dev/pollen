#pragma once

#include "config/config_types.h"

struct WaylandOutput;

namespace pollen::desktop::config {

  [[nodiscard]] std::int32_t
  resolveScreenFrameThickness(const ShellConfig::ScreenFrameConfig& frame, const WaylandOutput& output);

  void applyBarMonitorOverride(BarConfig& resolved, const BarMonitorOverride& ovr);
  [[nodiscard]] const BarMonitorOverride* matchingBarOverride(const BarConfig& base, const WaylandOutput& output);

  // Applies the first `[bar.<name>.monitor.*]` override matching `output` and makes room for the shell outline.
  [[nodiscard]] BarConfig
  resolveForOutput(const BarConfig& base, const ShellConfig& shell, const WaylandOutput& output);

} // namespace pollen::desktop::config
