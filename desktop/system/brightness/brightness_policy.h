#pragma once

#include "config/types/brightness.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>

class WaylandConnection;
struct BrightnessDisplay;
struct WaylandOutput;

namespace brightness {

  BrightnessBackendPreference backendPreferenceForOutput(const BrightnessConfig& config, const WaylandOutput* output);
  std::optional<std::string> backlightDeviceForOutput(const BrightnessConfig& config, const WaylandOutput* output);
  std::map<int, std::string> pinnedConnectorByBus(const BrightnessConfig& config, const WaylandConnection& wayland);
  const WaylandOutput* findOutputByConnector(const WaylandConnection& wayland, std::string_view connectorName);
  void applyOutputMetadata(BrightnessDisplay& display, const WaylandOutput& output);
  BrightnessDisplay disabledDisplayForOutput(const WaylandOutput& output);

} // namespace brightness
