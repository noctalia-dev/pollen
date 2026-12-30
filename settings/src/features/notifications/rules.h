#pragma once

#include "pollen-desktop-ipc/notification_filters.h"

#include <array>
#include <string_view>

namespace pollen::notifications {
  using desktop::ipc::notifications::Filter;
  using desktop::ipc::notifications::Filters;

  struct Action {
    const char* title;
    const char* hint;
    const char* glyph;
    bool popup, history, sound, bypass;

    void apply(Filter& filter) const;
    bool matches(const Filter& filter) const;
  };

  inline constexpr std::array<Action, 4> actions{{
      {"settings.filters.mute", "settings.filters.mute-hint", "volume-off", true, true, false, false},
      {"settings.filters.history", "settings.filters.history-hint", "history", false, true, false, false},
      {"settings.filters.block", "settings.filters.block-hint", "bell-off", false, false, false, false},
      {"settings.filters.allow", "settings.filters.allow-hint", "bell-ringing", true, true, true, true},
  }};

  struct Draft {
    Filter filter;
    std::string appName;
    std::string message;
    bool regex = false;
    bool expanded = false;
    std::optional<int> inheritedDuration;
    int timedDuration = 6000;

    explicit Draft(Filter initial);
    const char* error() const;
    Filter result(const Filters& existing) const;
  };
} // namespace pollen::notifications
