#pragma once

#include "pollen-desktop-ipc/control_center.h"

#include <cstdint>
#include <string>
#include <vector>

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

  std::vector<std::string> homeLeft = pollen::desktop::ipc::control_center::defaultLeft();
  std::vector<std::string> homeRight = pollen::desktop::ipc::control_center::defaultRight();
  bool showTileLabels = true;
  bool showSessionButton = true;
  bool showAvatarBorder = true;
  CalendarTabConfig calendarTab;
  MediaTabConfig mediaTab;
  bool operator==(const ControlCenterConfig&) const = default;
};

struct HomeLayoutEdits {
  ControlCenterConfig original;
  ControlCenterConfig draft;

  bool changed() const { return original.homeLeft != draft.homeLeft || original.homeRight != draft.homeRight; }
};

// A plugin source: where plugin code comes from. `Git` is a repo URL the host
// caches, updates, and exports plugin runtime files from; `Path` is an
// immutable local directory (e.g. a Nix store path) the host treats read-only
// (update/auto-update/remove are no-ops).
