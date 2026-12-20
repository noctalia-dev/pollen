#pragma once

#include <optional>
#include <string>

struct LocationConfig {
  // Single source of truth for "where am I". Resolution priority:
  //   auto_locate (IP) -> address (geocoded) -> manual latitude/longitude.
  // When customSchedule is true, explicit sunset/sunrise times override coordinates.
  // Consumed by the weather service, night light, and theme auto mode.
  bool autoLocate = false;     // resolve coordinates from IP geolocation
  std::string address;         // geocoded when auto_locate is off and this is non-empty
  bool customSchedule = false; // when true, use sunset/sunrise times instead of coordinates
  std::string sunset;          // HH:MM night start, used only when customSchedule is true
  std::string sunrise;         // HH:MM day start, used only when customSchedule is true
  std::optional<double> latitude;
  std::optional<double> longitude;

  bool operator==(const LocationConfig&) const = default;
};
