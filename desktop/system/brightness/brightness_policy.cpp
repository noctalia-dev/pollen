#include "system/brightness/brightness_policy.h"

#include "config/config_types.h"
#include "core/log.h"
#include "system/brightness/brightness_service.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <set>

namespace brightness {

  namespace {
    constexpr Logger kLog("brightness");
  } // namespace

  BrightnessBackendPreference backendPreferenceForOutput(const BrightnessConfig& config, const WaylandOutput* output) {
    if (output == nullptr) {
      return BrightnessBackendPreference::Auto;
    }

    for (const auto& override : config.monitorOverrides) {
      if (override.match.empty() || !outputMatchesSelector(override.match, *output)) {
        continue;
      }
      if (override.backend.has_value()) {
        return *override.backend;
      }
      break;
    }

    return BrightnessBackendPreference::Auto;
  }

  std::optional<std::string> backlightDeviceForOutput(const BrightnessConfig& config, const WaylandOutput* output) {
    if (output == nullptr) {
      return std::nullopt;
    }

    for (const auto& override : config.monitorOverrides) {
      if (override.match.empty() || !outputMatchesSelector(override.match, *output)) {
        continue;
      }
      if (override.backlightDevice.has_value()) {
        return override.backlightDevice;
      }
      break;
    }

    return std::nullopt;
  }

  std::map<int, std::string> pinnedConnectorByBus(const BrightnessConfig& config, const WaylandConnection& wayland) {
    std::map<int, std::string> pins;
    std::set<int> contestedBuses;

    for (const auto& output : wayland.outputs()) {
      if (output.connectorName.empty()) {
        continue;
      }

      const auto override = std::ranges::find_if(config.monitorOverrides, [&output](const auto& entry) {
        return !entry.match.empty() && outputMatchesSelector(entry.match, output);
      });
      if (override == config.monitorOverrides.end() || !override->ddcBus.has_value()) {
        continue;
      }
      const BrightnessBackendPreference preference = backendPreferenceForOutput(config, &output);
      if (preference == BrightnessBackendPreference::None || preference == BrightnessBackendPreference::Backlight) {
        kLog.debug(
            "ignoring ddc_bus={} pin for '{}' because backend is disabled/backlight", *override->ddcBus,
            output.connectorName
        );
        continue;
      }

      if (const auto [it, inserted] = pins.try_emplace(*override->ddcBus, output.connectorName); !inserted) {
        kLog.warn(
            "multiple outputs match ddc_bus={} ('{}' and '{}'); ignoring ambiguous pin", *override->ddcBus, it->second,
            output.connectorName
        );
        contestedBuses.insert(*override->ddcBus);
      }
    }

    for (const int contestedBus : contestedBuses) {
      pins.erase(contestedBus);
    }
    return pins;
  }

  const WaylandOutput* findOutputByConnector(const WaylandConnection& wayland, std::string_view connectorName) {
    if (connectorName.empty()) {
      return nullptr;
    }
    for (const auto& output : wayland.outputs()) {
      if (output.connectorName == connectorName) {
        return &output;
      }
    }
    return nullptr;
  }

  void applyOutputMetadata(BrightnessDisplay& display, const WaylandOutput& output) {
    display.label = output.description.empty() ? output.connectorName : output.description;
    display.physicalWidth = output.width;
    display.physicalHeight = output.height;
    display.logicalWidth = output.logicalWidth;
    display.logicalHeight = output.logicalHeight;
    display.scaleNumerator = output.configuredScaleNumerator;
  }

  BrightnessDisplay disabledDisplayForOutput(const WaylandOutput& output) {
    BrightnessDisplay display;
    display.id = output.connectorName;
    display.controllable = false;
    applyOutputMetadata(display, output);
    if (display.label.empty()) {
      display.label = output.connectorName;
    }
    return display;
  }

} // namespace brightness
