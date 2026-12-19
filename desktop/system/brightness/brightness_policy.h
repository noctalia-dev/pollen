#pragma once

#include "config/types/brightness.h"

#include <map>
#include <optional>
#include <string>

class WaylandConnection;
struct WaylandOutput;

namespace brightness {

  BrightnessBackendPreference backendPreferenceForOutput(const BrightnessConfig& config, const WaylandOutput* output);
  std::optional<std::string> backlightDeviceForOutput(const BrightnessConfig& config, const WaylandOutput* output);
  std::map<int, std::string> pinnedConnectorByBus(const BrightnessConfig& config, const WaylandConnection& wayland);

} // namespace brightness
