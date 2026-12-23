#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using GCancellable = struct _GCancellable;

namespace pollen::timedate {
  inline constexpr auto service = "org.freedesktop.timedate1";
  inline constexpr auto path = "/org/freedesktop/timedate1";

  enum class Sync { Unavailable, Manual, Waiting, Synchronized };
  struct State {
    std::string zone;
    Sync sync;
    bool automatic() const { return sync == Sync::Waiting || sync == Sync::Synchronized; }
    bool operator==(const State&) const = default;
  };

  struct LocalTime {
    std::string date, time, offset;
  };

  struct Inspect {
    bool listZones;
  };
  struct SetSync {
    bool enabled;
  };
  struct SetZone {
    std::string zone;
  };
  struct SetTime {
    std::string zone, date, time;
  };
  using Request = std::variant<Inspect, SetSync, SetZone, SetTime>;
  enum class Error { Unavailable, Denied, Failed, Changed, Date, Time, Zone, Skipped, Ambiguous };
  struct Snapshot {
    State state;
    std::optional<std::vector<std::string>> zones;
  };

  std::optional<LocalTime> now(const std::string& zone);
  std::expected<std::int64_t, Error> timestamp(const SetTime& input);
  std::string zoneName(std::string id);
  std::vector<std::string> matches(const std::vector<std::string>& zones, std::string_view query);
  // May wait for interactive authorization. Only call from a worker.
  std::expected<Snapshot, Error> run(const Request& request, GCancellable* cancel);
} // namespace pollen::timedate
