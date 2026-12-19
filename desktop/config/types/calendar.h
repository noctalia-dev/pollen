#pragma once

#include <cstdint>
#include <string>
#include <vector>

enum class CalendarCredentialSource : std::uint8_t {
  SecretService = 0,
  File = 1,
};

struct CalendarConfig {
  // A single connected account. Google refresh tokens and Secret Service-backed CalDAV passwords
  // are not stored here. id must be [a-z0-9_] because it identifies durable credential records.
  struct Account {
    std::string id;
    std::string type; // "google" | "caldav" | "ics" | "vdir"
    std::string displayName;
    std::string color;                  // optional "#rrggbb" override
    std::string provider;               // "icloud" | "custom" (caldav only)
    std::string serverUrl;              // CalDAV discovery root (custom only; provider presets own theirs)
    std::string username;               // CalDAV login (caldav only)
    std::vector<std::string> calendars; // discovered collection ids; empty = all
    CalendarCredentialSource credentialSource = CalendarCredentialSource::SecretService; // CalDAV only
    std::string passwordFile;   // required for file-backed CalDAV credentials
    std::string clientCertFile; // optional mTLS client certificate, PEM (caldav only)
    std::string clientKeyFile;  // optional mTLS client key, PEM (caldav only)
    std::string path;           // directory path for vdir/local accounts

    bool operator==(const Account&) const = default;
  };

  // Event reminder notifications. Gated by CalendarConfig::enabled.
  struct Reminders {
    bool enabled = true;
    // Honor per-event reminders (VALARM triggers, Google reminder overrides). When false, every
    // event uses defaultLeadMinutes instead.
    bool useEventReminders = true;
    // Fallback lead for events that carry no reminder of their own. 0 = notify at event start.
    std::int32_t defaultLeadMinutes = 10;
    // "HH:MM" local time for the once-a-day all-day event digest; empty disables it.
    std::string allDayDigestTime = "09:00";

    bool operator==(const Reminders&) const = default;
  };

  bool enabled = false;
  bool dedupeEvents = false; // collapse an occurrence that appears in more than one calendar, across accounts too
  std::vector<std::string> dedupeIgnorePatterns; // regexes stripped from a title before two events are compared
  std::int32_t refreshMinutes = 15;
  std::string eventDateFormat = "%A %e %B";
  std::string eventTimeFormat = "%H:%M";
  Reminders reminders;
  std::vector<Account> accounts;

  bool operator==(const CalendarConfig&) const = default;
};
