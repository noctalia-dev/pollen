#include "dbus/mpris/mpris_active_policy.h"

#include "util/string_utils.h"

#include <algorithm>
#include <chrono>

namespace {

  std::string normalizeFilterToken(std::string_view value) { return StringUtils::toLower(StringUtils::trim(value)); }

} // namespace

namespace mpris {

  std::optional<std::string> ActivePlayerPolicy::choose(const Players& players, const Tracking& tracking) const {
    const auto isDismissed = [this](const std::string& busName) { return stopped.contains(busName); };

    if (pinned.has_value()) {
      const auto it = players.find(*pinned);
      if (it != players.end() && !isBlacklisted(it->second) && !isDismissed(*pinned)) {
        // kLog.debug("choose active player source=pinned name={}", *pinned);
        return pinned;
      }
    }

    std::optional<std::string> mostRecentPlaying;
    std::chrono::steady_clock::time_point mostRecentPlayingAt{};
    for (const auto& [busName, player] : players) {
      if (isBlacklisted(player) || isDismissed(busName) || player.playbackStatus != "Playing") {
        continue;
      }
      const auto trackingIt = tracking.find(busName);
      const auto seenAt = trackingIt != tracking.end() && trackingIt->second.lastPlayingUpdate.has_value()
          ? *trackingIt->second.lastPlayingUpdate
          : std::chrono::steady_clock::time_point{};
      if (!mostRecentPlaying.has_value() || seenAt > mostRecentPlayingAt) {
        mostRecentPlaying = busName;
        mostRecentPlayingAt = seenAt;
      }
    }
    if (mostRecentPlaying.has_value()) {
      // kLog.debug("choose active player source=recent_playing name={}", *mostRecentPlaying);
      return mostRecentPlaying;
    }

    if (!lastActive.empty()) {
      const auto it = players.find(lastActive);
      if (it != players.end() && !isBlacklisted(it->second) && !isDismissed(lastActive)) {
        // kLog.debug("choose active player source=last_active name={}", lastActive);
        return lastActive;
      }
    }

    for (const auto& [busName, player] : players) {
      if (!isBlacklisted(player) && !isDismissed(busName)) {
        // kLog.debug("choose active player source=first_cached name={}", busName);
        return busName;
      }
    }

    // kLog.debug("choose active player source=none");
    return std::nullopt;
  }

  bool ActivePlayerPolicy::isBlacklisted(const MprisPlayerInfo& player) const {
    if (m_blacklist.empty()) {
      return false;
    }

    const std::string busName = normalizeFilterToken(player.busName);
    const std::string identity = normalizeFilterToken(player.identity);
    const std::string desktopEntry = normalizeFilterToken(player.desktopEntry);

    return std::ranges::any_of(m_blacklist, [&](const auto& token) {
      if (token == busName || token == identity || token == desktopEntry) {
        return true;
      }
      return !token.empty() && busName.contains(token);
    });
  }

  bool ActivePlayerPolicy::setBlacklist(const std::vector<std::string>& blacklist) {
    std::unordered_set<std::string> seen;
    std::vector<std::string> normalized;
    normalized.reserve(blacklist.size());

    for (const auto& raw : blacklist) {
      const std::string token = normalizeFilterToken(raw);
      if (token.empty()) {
        continue;
      }
      if (seen.insert(token).second) {
        normalized.push_back(token);
      }
    }

    if (m_blacklist == normalized) {
      return false;
    }

    m_blacklist = std::move(normalized);
    return true;
  }

} // namespace mpris
