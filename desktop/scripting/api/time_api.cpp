#include "scripting/api/time_api.h"

#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"
#include "time/time_format.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace scripting {

  namespace {
    // nowMs() -> wall-clock milliseconds since the Unix epoch. os.time() and platform.formatTime()
    // are both whole-second, so this is the only way a plugin can see sub-second time, e.g. to phase
    // its own updates onto a second boundary.
    int luau_nowMs(lua_State* L) {
      const auto since = std::chrono::system_clock::now().time_since_epoch();
      const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(since).count();
      lua_pushnumber(L, static_cast<double>(ms));
      return 1;
    }

    int luau_formatTime(lua_State* L) {
      const std::string_view pattern = checkString(L, 1);

      std::int64_t unixSeconds = 0;
      if (lua_isnoneornil(L, 2)) {
        unixSeconds = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
      } else {
        const double raw = luaL_checknumber(L, 2);
        if (!std::isfinite(raw)) {
          luaL_argerror(L, 2, "expected finite unix timestamp");
        }
        unixSeconds = static_cast<std::int64_t>(raw);
      }

      std::string_view timezone;
      if (!lua_isnoneornil(L, 3)) {
        timezone = checkString(L, 3);
      }

      const std::string result = timezone.empty() ? formatLocalUnixTime(unixSeconds, pattern)
                                                  : formatTimezoneUnixTime(unixSeconds, pattern, timezone);
      pushString(L, result);
      return 1;
    }

    int luau_timeFormat(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      std::string format = context.shell.timeFormat();
      if (format.empty()) {
        format = "%H:%M";
      }
      pushString(L, format);
      return 1;
    }

    int luau_dateFormat(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      std::string format = context.shell.dateFormat();
      if (format.empty()) {
        format = "%A, %x";
      }
      pushString(L, format);
      return 1;
    }

    int luau_isValidTimezone(lua_State* L) {
      const std::string_view name = checkString(L, 1);
      lua_pushboolean(L, isValidTimezone(name) ? 1 : 0);
      return 1;
    }

    // calendarEvents() -> the merged, read-only snapshot of synced calendar events, or nil when the
    // calendar has never completed a sync (no accounts, sync still pending, or every account failing).
    //
    //   { { id, title, calendarName, colorHex, location, url, startMs, endMs, allDay }, ... }
    //
    // Recurring events arrive already expanded by the provider, so every entry is one concrete
    // instance with its own resolved startMs/endMs (wall-clock milliseconds, same base as nowMs()).
    // `url` is the resolved http(s) meeting link and is empty when the event has none; it is already
    // scheme-filtered host-side, so a plugin can hand it to xdg-open. Read-only by design: plugins
    // observe the shell's calendar, they do not mutate it.
    int luau_calendarEvents(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      const auto snapshot = context.shell.calendarEvents();
      if (!snapshot || !snapshot->valid) {
        lua_pushnil(L);
        return 1;
      }

      lua_createtable(L, static_cast<int>(snapshot->events.size()), 0);
      int index = 1;
      for (const auto& event : snapshot->events) {
        lua_createtable(L, 0, 9);
        setTableString(L, "id", event.id);
        setTableString(L, "title", event.title);
        setTableString(L, "calendarName", event.calendarName);
        setTableString(L, "colorHex", event.colorHex);
        setTableString(L, "location", event.location);
        setTableString(L, "url", event.url);
        setTableNumber(L, "startMs", std::chrono::duration<double, std::milli>(event.start.time_since_epoch()).count());
        setTableNumber(L, "endMs", std::chrono::duration<double, std::milli>(event.end.time_since_epoch()).count());
        setTableBool(L, "allDay", event.allDay);
        lua_rawseti(L, -2, index);
        ++index;
      }
      return 1;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"nowMs", luau_nowMs},
        {"formatTime", luau_formatTime},
        {"timeFormat", luau_timeFormat},
        {"dateFormat", luau_dateFormat},
        {"isValidTimezone", luau_isValidTimezone},
        {"calendarEvents", luau_calendarEvents},
    };
  } // namespace

  void bindTimeApi(lua_State* L, ApiModuleContext& context) { bind(L, kFunctions, context); }

} // namespace scripting
