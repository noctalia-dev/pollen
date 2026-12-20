#pragma once

#include "calendar/calendar_types.h"
#include "calendar/sync_failure.h"
#include "config/config_types.h"

#include <chrono>
#include <functional>
#include <vector>

class HttpClient;

namespace calendar {

  using IcsCallback = std::function<void(SyncFailure failure, std::vector<CalendarEvent> events)>;

  // Downloads an ICS subscription (http(s) or webcal(s)) and parses the events in the window, labelled
  // with the account's name and color.
  void fetchIcsCalendar(
      HttpClient& http, const CalendarConfig::Account& account, std::chrono::system_clock::time_point windowStart,
      std::chrono::system_clock::time_point windowEnd, IcsCallback done
  );

} // namespace calendar
