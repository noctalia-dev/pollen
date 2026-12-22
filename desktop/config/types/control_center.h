#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct ShortcutConfig {
  std::string type;
  bool operator==(const ShortcutConfig&) const = default;
};

struct ControlCenterConfig {
  struct CalendarTabConfig {
    bool showEventsCard = true;
    bool showWeekNumbers = false;
    bool showEventsLocation = false;
    bool hidePastEvents = false; // false keeps every finished event in today's list
    // With hidePastEvents, hide today's events that ended more than this many minutes ago. 0 = as soon as they end.
    std::int32_t pastEventsThresholdMinutes = 30;
    bool operator==(const CalendarTabConfig&) const = default;
  };

  struct MediaTabConfig {
    bool showVisualizer = true;
    bool operator==(const MediaTabConfig&) const = default;
  };

  std::vector<ShortcutConfig> shortcuts;
  std::vector<std::string> hiddenTabs; // tab keys (see kTabs) the user has hidden; empty = all available shown
  bool showShortcutLabels = true;
  bool showSessionButton = true;
  bool showAvatarBorder = true;
  CalendarTabConfig calendarTab;
  MediaTabConfig mediaTab;
  bool operator==(const ControlCenterConfig&) const = default;
};

// A plugin source: where plugin code comes from. `Git` is a repo URL the host
// caches, updates, and exports plugin runtime files from; `Path` is an
// immutable local directory (e.g. a Nix store path) the host treats read-only
// (update/auto-update/remove are no-ops).
