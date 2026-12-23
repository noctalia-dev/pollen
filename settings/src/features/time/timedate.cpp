#include "features/time/timedate.h"

#include "util/string_utils.h"

#include <algorithm>
#include <charconv>
#include <gio/gio.h>

namespace pollen::timedate {
  namespace {
    std::string format(GDateTime* date, const char* pattern) {
      g_autofree char* text = g_date_time_format(date, pattern);
      return text ? text : "";
    }

    int number(std::string_view digits) {
      int result = 0;
      const auto* end = digits.data() + digits.size();
      auto [ptr, error] = std::from_chars(digits.data(), end, result);
      return ptr == end && error == std::errc{} ? result : 0;
    }

    std::optional<State> readState(GDBusConnection* bus, GCancellable* cancel) {
      g_autoptr(GVariant) reply = g_dbus_connection_call_sync(
          bus, service, path, "org.freedesktop.DBus.Properties", "GetAll", g_variant_new("(s)", service),
          G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 3000, cancel, nullptr
      );
      if (!reply) {
        return std::nullopt;
      }
      g_autoptr(GVariant) fields = g_variant_get_child_value(reply, 0);
      const char* zone = nullptr;
      gboolean automatic = false, canSync = false, synchronized = false;
      if (!g_variant_lookup(fields, "Timezone", "&s", &zone)
          || !*zone
          || !g_variant_lookup(fields, "NTP", "b", &automatic)) {
        return std::nullopt;
      }
      g_variant_lookup(fields, "CanNTP", "b", &canSync);
      g_variant_lookup(fields, "NTPSynchronized", "b", &synchronized);
      return State{
          zone,
          automatic ? (synchronized ? Sync::Synchronized : Sync::Waiting) : (canSync ? Sync::Manual : Sync::Unavailable)
      };
    }

    std::vector<std::string> zones(GDBusConnection* bus, GCancellable* cancel) {
      g_autoptr(GVariant) reply = g_dbus_connection_call_sync(
          bus, service, path, service, "ListTimezones", nullptr, G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, 3000,
          cancel, nullptr
      );
      if (!reply) {
        return {};
      }
      std::vector<std::string> result;
      g_autoptr(GVariant) names = g_variant_get_child_value(reply, 0);
      GVariantIter iter;
      g_variant_iter_init(&iter, names);
      const char* name = nullptr;
      while (g_variant_iter_next(&iter, "&s", &name)) {
        if (*name) {
          result.emplace_back(name);
        }
      }
      std::ranges::sort(result);
      return result;
    }

    std::expected<void, Error> write(GDBusConnection* bus, const char* method, GVariant* args, GCancellable* cancel) {
      g_autoptr(GError) error = nullptr;
      g_autoptr(GVariant) result = g_dbus_connection_call_sync(
          bus, service, path, service, method, args, G_VARIANT_TYPE_UNIT,
          G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION, 120000, cancel, &error
      );
      if (result) {
        return {};
      }
      g_autofree char* remote = g_dbus_error_get_remote_error(error);
      if (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED)
          || g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_AUTH_FAILED)
          || g_strcmp0(remote, "org.freedesktop.DBus.Error.InteractiveAuthorizationRequired") == 0
          || g_strcmp0(remote, "org.freedesktop.PolicyKit1.Error.NotAuthorized") == 0) {
        return std::unexpected(Error::Denied);
      }
      return std::unexpected(Error::Failed);
    }
  } // namespace

  std::optional<LocalTime> now(const std::string& zone) {
    g_autoptr(GTimeZone) tz = zone.empty() ? g_time_zone_new_local() : g_time_zone_new_identifier(zone.c_str());
    if (!tz) {
      return std::nullopt;
    }
    g_autoptr(GDateTime) time = g_date_time_new_now(tz);
    if (!time) {
      return std::nullopt;
    }
    return LocalTime{format(time, "%F"), format(time, "%H:%M"), format(time, "UTC%:z")};
  }

  std::expected<std::int64_t, Error> timestamp(const SetTime& input) {
    const std::string_view date = input.date;
    if (date.size() != 10 || date[4] != '-' || date[7] != '-') {
      return std::unexpected(Error::Date);
    }
    const auto minutes = StringUtils::clockMinutes(input.time);
    if (!minutes) {
      return std::unexpected(Error::Time);
    }
    g_autoptr(GDateTime) wall = g_date_time_new_utc(
        number(date.substr(0, 4)), number(date.substr(5, 2)), number(date.substr(8, 2)), *minutes / 60, *minutes % 60, 0
    );
    if (!wall) {
      return std::unexpected(Error::Date);
    }
    g_autoptr(GTimeZone) tz = g_time_zone_new_identifier(input.zone.c_str());
    if (!tz) {
      return std::unexpected(Error::Zone);
    }
    // Local wall times may be skipped or repeated at a DST transition (timedate_test).
    const auto seconds = g_date_time_to_unix(wall);
    const int standard = g_time_zone_find_interval(tz, G_TIME_TYPE_STANDARD, seconds);
    const int daylight = g_time_zone_find_interval(tz, G_TIME_TYPE_DAYLIGHT, seconds);
    if (standard < 0 || daylight < 0) {
      return std::unexpected(Error::Skipped);
    }
    const int offset = g_time_zone_get_offset(tz, standard);
    if (offset != g_time_zone_get_offset(tz, daylight)) {
      return std::unexpected(Error::Ambiguous);
    }
    if (seconds < offset) {
      return std::unexpected(Error::Date);
    }
    return (seconds - offset) * G_USEC_PER_SEC;
  }

  std::string zoneName(std::string id) {
    std::ranges::replace(id, '_', ' ');
    return id;
  }

  std::vector<std::string> matches(const std::vector<std::string>& zones, std::string_view query) {
    const auto terms = StringUtils::splitWhitespace(StringUtils::normalizeForSearch(zoneName(std::string(query))));
    std::vector<std::string> result;
    for (const auto& zone : zones) {
      const auto name = StringUtils::normalizeForSearch(zoneName(zone));
      if (std::ranges::all_of(terms, [&](const auto& term) { return name.contains(term); })) {
        result.push_back(zone);
      }
    }
    return result;
  }

  std::expected<Snapshot, Error> run(const Request& request, GCancellable* cancel) {
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, cancel, nullptr);
    if (!bus) {
      return std::unexpected(Error::Unavailable);
    }
    auto state = readState(bus, cancel);
    if (!state) {
      return std::unexpected(Error::Unavailable);
    }
    if (const auto* inspect = std::get_if<Inspect>(&request)) {
      Snapshot snapshot{*state, std::nullopt};
      if (inspect->listZones) {
        snapshot.zones = zones(bus, cancel);
      }
      return snapshot;
    }
    std::expected<void, Error> result;
    if (const auto* sync = std::get_if<SetSync>(&request)) {
      if (state->sync == Sync::Unavailable) {
        return std::unexpected(Error::Unavailable);
      }
      result = write(bus, "SetNTP", g_variant_new("(bb)", sync->enabled, true), cancel);
    } else if (const auto* zone = std::get_if<SetZone>(&request)) {
      if (!std::ranges::contains(zones(bus, cancel), zone->zone)) {
        return std::unexpected(Error::Zone);
      }
      result = write(bus, "SetTimezone", g_variant_new("(sb)", zone->zone.c_str(), true), cancel);
    } else {
      const auto& input = std::get<SetTime>(request);
      if (input.zone != state->zone || state->automatic()) {
        return std::unexpected(Error::Changed);
      }
      const auto usec = timestamp(input);
      if (!usec) {
        return std::unexpected(usec.error());
      }
      result = write(bus, "SetTime", g_variant_new("(xbb)", static_cast<gint64>(*usec), false, true), cancel);
    }
    if (!result) {
      return std::unexpected(result.error());
    }
    state = readState(bus, cancel);
    if (!state) {
      return std::unexpected(Error::Unavailable);
    }
    return Snapshot{std::move(*state), std::nullopt};
  }
} // namespace pollen::timedate
