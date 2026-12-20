#pragma once

#include "dbus/mpris/mpris_position.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mpris {

  // Which player the media controls act on: a pinned choice, else the most recently started playing
  // one, else the last active one, else any. Blacklisted and stop-dismissed players never qualify.
  class ActivePlayerPolicy {
  public:
    using Players = std::unordered_map<std::string, MprisPlayerInfo>;
    using Tracking = std::unordered_map<std::string, PlayerTracking>;

    [[nodiscard]] std::optional<std::string> choose(const Players& players, const Tracking& tracking) const;
    [[nodiscard]] bool isBlacklisted(const MprisPlayerInfo& player) const;
    // Stores the normalized, deduplicated list; returns whether it changed.
    bool setBlacklist(const std::vector<std::string>& blacklist);
    [[nodiscard]] const std::vector<std::string>& blacklist() const noexcept { return m_blacklist; }

    std::unordered_set<std::string> stopped; // dismissed by Stop until they play again
    std::string lastActive;
    std::optional<std::string> pinned;

  private:
    std::vector<std::string> m_blacklist;
  };

} // namespace mpris
