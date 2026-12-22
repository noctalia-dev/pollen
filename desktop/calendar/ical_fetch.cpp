#include "calendar/ical_fetch.h"

#include "calendar/ical_parser.h"
#include "core/log.h"
#include "net/http_client.h"

#include <cctype>
#include <string_view>
#include <utility>

namespace {

  constexpr Logger kLog("calendar");

} // namespace

namespace calendar {

  void fetchIcsCalendar(
      HttpClient& http, const CalendarConfig::Account& account, std::chrono::system_clock::time_point windowStart,
      std::chrono::system_clock::time_point windowEnd, IcsCallback done
  ) {
    std::string url = account.serverUrl;
    if (url.empty()) {
      kLog.warn("ics account {} is missing server_url", account.id);
      done(SyncFailure::Configuration, {});
      return;
    }

    const std::string accountId = account.id;
    const std::string displayName = account.displayName;
    const std::string colorHex = account.color;

    // Normalize webcal:// (and webcals://) so libcurl accepts it; scheme match is case-insensitive.
    auto iEqualsPrefix = [](std::string_view s, std::string_view prefix) {
      if (s.size() < prefix.size()) {
        return false;
      }
      for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[i])) != prefix[i]) {
          return false;
        }
      }
      return true;
    };
    if (iEqualsPrefix(url, "webcal://")) {
      url.replace(0, std::string_view("webcal").size(), "https");
    } else if (iEqualsPrefix(url, "webcals://")) {
      url.replace(0, std::string_view("webcals").size(), "https");
    }

    HttpRequest req;
    req.url = std::move(url);
    req.sensitiveUrl = true;
    req.followRedirects = true;
    req.headers.emplace_back("Accept: text/calendar, */*;q=0.5");

    http.request(
        std::move(req),
        [accountId, displayName, colorHex, windowStart, windowEnd, done = std::move(done)](HttpResponse resp) {
          if (!resp.transportOk || resp.status != 200) {
            kLog.warn("failed to fetch ics for account {}: http status {}", accountId, resp.status);
            done(syncFailureFromResponse(resp), {});
            return;
          }

          ICalParseControl control{};
          auto result = parseICalEvents(resp.body, windowStart, windowEnd, control);
          for (auto& event : result.events) {
            event.calendarName = displayName;
            if (event.colorHex.empty() && !colorHex.empty()) {
              event.colorHex = colorHex;
            }
          }

          switch (result.status) {
          case ICalParseStatus::Complete:
            done(SyncFailure::None, std::move(result.events));
            return;
          case ICalParseStatus::Cancelled:
            kLog.warn("iCalendar parsing was cancelled for id {}", accountId);
            done(SyncFailure::Cancelled, {});
            return;
          case ICalParseStatus::InvalidCalendar:
            kLog.warn("The URL for {} returned an invalid ICS calendar", accountId);
            break;
          case ICalParseStatus::WorkBudgetExceeded:
            kLog.warn("iCalendar recurrence expansion exceeded the work limit for id {}", accountId);
            break;
          }
          done(SyncFailure::InvalidResponse, {});
        }
    );
  }

} // namespace calendar
