#include "dbus/mpris/mpris_service.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "core/timer_manager.h"
#include "dbus/session_bus.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <sdbus-c++/IProxy.h>
#include <sdbus-c++/Types.h>
#include <string>
#include <string_view>
#include <utility>

namespace {

  constexpr auto kPropertiesInterface = "org.freedesktop.DBus.Properties";
  constexpr auto kMprisRootInterface = "org.mpris.MediaPlayer2";
  constexpr auto kMprisPlayerInterface = "org.mpris.MediaPlayer2.Player";
  constexpr auto kPropertiesDebounceWindow = std::chrono::milliseconds{120};
  constexpr auto kVolumeHoldWindow = std::chrono::milliseconds{800};
  constexpr auto kVolumeHoldMinIpcInterval = std::chrono::milliseconds{50};
  const sdbus::ObjectPath kMprisPath{"/org/mpris/MediaPlayer2"};

  constexpr Logger kLog("mpris");
  constexpr auto kPositionRetryInterval = std::chrono::milliseconds{1000};
  constexpr auto kPositionCandidateRetryInterval = std::chrono::milliseconds{250};
  constexpr auto kPositionRetryInitialBackoff = std::chrono::milliseconds{2000};
  constexpr auto kPositionRetryMaxBackoff = std::chrono::milliseconds{30'000};
  // Threshold for consecutive failures while fetching full player properties in addOrRefreshPlayer.
  constexpr int kPlayerPropertiesFailureThreshold = 5;
} // namespace

MprisService::MprisService(SessionBus& bus)
    : m_bus(bus), m_discovery(
                      bus, [this](const std::string& busName) { addOrRefreshPlayer(busName); },
                      [this](const std::string& busName) { removePlayer(busName); }
                  ) {
  m_discovery.start();
}

const std::unordered_map<std::string, MprisPlayerInfo>& MprisService::players() const noexcept { return m_players; }

std::vector<MprisPlayerInfo> MprisService::listPlayers() const {
  std::vector<MprisPlayerInfo> result;
  result.reserve(m_players.size());
  for (const auto& [_, player] : m_players) {
    if (m_policy.isBlacklisted(player)) {
      continue;
    }
    result.push_back(projectedPlayerInfo(player));
  }

  std::ranges::sort(result, {}, &MprisPlayerInfo::busName);
  return result;
}

std::optional<MprisPlayerInfo> MprisService::activePlayer() const {
  std::scoped_lock lock(m_playerMutex);
  const auto active = chooseActivePlayer();
  if (!active.has_value()) {
    return std::nullopt;
  }

  const auto it = m_players.find(*active);
  if (it == m_players.end()) {
    return std::nullopt;
  }
  return projectedPlayerInfo(it->second);
}

void MprisService::refreshPlayerPosition(const std::string& busName, bool notifyChange) {
  const auto proxyIt = m_playerProxies.find(busName);
  if (proxyIt == m_playerProxies.end() || !m_players.contains(busName)) {
    return;
  }

  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
  try {
    proxyIt->second->callMethodAsync("Get")
        .onInterface(kPropertiesInterface)
        .withArguments(std::string{kMprisPlayerInterface}, std::string{"Position"})
        .uponReplyInvoke([this, aliveGuard, busName,
                          notifyChange](std::optional<sdbus::Error> err, const sdbus::Variant& value) {
          if (aliveGuard.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.warn("position refresh failed name={} err={}", busName, err->what());
            return;
          }
          const auto rawPositionUs = value.get<int64_t>();
          DeferredCall::callLater([this, aliveGuard, busName, notifyChange, rawPositionUs] {
            if (aliveGuard.expired()) {
              return;
            }
            applyPositionSample(busName, rawPositionUs, notifyChange);
          });
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("position refresh dispatch failed name={} err={}", busName, e.what());
  }
}

bool MprisService::shouldRetryPropertiesRefresh(const std::string& busName) const {
  return track(busName).propertiesFailures < kPlayerPropertiesFailureThreshold;
}

std::chrono::milliseconds MprisService::propertiesRefreshRetryInterval(
    const std::string& busName, std::chrono::milliseconds fallback, bool usePropertiesBackoff
) const {
  if (!usePropertiesBackoff) {
    return fallback;
  }
  if (const auto backoff = track(busName).propertiesRefreshBackoff; backoff.count() > 0) {
    return backoff;
  }
  return fallback;
}

void MprisService::schedulePositionRefreshRetry(
    const std::string& busName, std::chrono::milliseconds fallback, bool usePropertiesBackoff
) {
  auto& timerId = track(busName).positionResyncTimer;
  const std::weak_ptr<void> timerAliveGuard = m_aliveGuard;
  const auto retryInterval = propertiesRefreshRetryInterval(busName, fallback, usePropertiesBackoff);
  timerId = TimerManager::instance().start(timerId, retryInterval, [this, timerAliveGuard, busName] {
    if (timerAliveGuard.expired()) {
      return;
    }
    refreshPlayerPosition(busName, true);
  });
}

void MprisService::applyPositionSample(const std::string& busName, int64_t rawPositionUs, bool notifyChange) {
  const auto playerIt = m_players.find(busName);
  if (playerIt == m_players.end()) {
    return;
  }
  auto& player = playerIt->second;
  auto& tracking = track(busName);
  const auto previous = player.positionUs;
  mpris::SampleResult result;
  {
    std::scoped_lock lock(m_playerMutex);
    result = mpris::evaluatePositionSample(player, tracking, rawPositionUs, std::chrono::steady_clock::now());
    if (result.action != mpris::SampleAction::Ignore) {
      player.positionUs = result.action == mpris::SampleAction::Accept ? result.positionUs : 0;
    }
  }

  if (result.retry != mpris::SampleRetry::None && shouldRetryPropertiesRefresh(busName)) {
    const bool candidate = result.retry == mpris::SampleRetry::Candidate;
    schedulePositionRefreshRetry(
        busName, candidate ? kPositionCandidateRetryInterval : kPositionRetryInterval, !candidate
    );
  }
  if (previous != player.positionUs && notifyChange && m_changeCallback) {
    m_changeCallback();
  }
}

MprisPlayerInfo MprisService::projectedPlayerInfo(const MprisPlayerInfo& player) const {
  MprisPlayerInfo projected = player;
  projected.positionUs = projectedPositionUs(player);
  return projected;
}

std::int64_t MprisService::projectedPositionUs(const MprisPlayerInfo& player) const {
  return mpris::projectPositionUs(player, track(player.busName), std::chrono::steady_clock::now());
}

void MprisService::refreshPlayers() {
  kLog.debug("manual player refresh requested players_cached={}", m_players.size());
  m_discovery.discover();
}

std::function<void(std::optional<sdbus::Error>)>
MprisService::makeAsyncReplyHandler(std::string op, std::string busName) {
  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
  return [this, aliveGuard, op = std::move(op), busName = std::move(busName)](std::optional<sdbus::Error> err) {
    if (aliveGuard.expired()) {
      return;
    }
    if (err.has_value()) {
      kLog.warn("{} failed name={} err={}", op, busName, err->what());
      return;
    }

    DeferredCall::callLater([this, aliveGuard, busName] {
      if (aliveGuard.expired()) {
        return;
      }
      addOrRefreshPlayer(busName);
    });
  };
}

bool MprisService::playPause(const std::string& busName) { return invokeControl(busName, "PlayPause", true); }

bool MprisService::play(const std::string& busName) {
  const auto it = m_players.find(busName);
  if (it != m_players.end() && it->second.playbackStatus == "Playing") {
    return true;
  }
  return invokeControl(busName, "Play", true);
}

bool MprisService::pause(const std::string& busName) {
  const auto it = m_players.find(busName);
  if (it != m_players.end() && it->second.playbackStatus != "Playing") {
    return true;
  }
  return invokeControl(busName, "Pause");
}

bool MprisService::stop(const std::string& busName) {
  const auto it = m_players.find(busName);
  if (it == m_players.end()) {
    return false;
  }
  if (!canInvoke(it->second, "Stop")) {
    return false;
  }

  const auto proxyIt = m_playerProxies.find(busName);
  if (proxyIt == m_playerProxies.end()) {
    return false;
  }

  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
  try {
    proxyIt->second->callMethodAsync("Stop")
        .onInterface(kMprisPlayerInterface)
        .uponReplyInvoke([this, aliveGuard, busName](std::optional<sdbus::Error> err) {
          if (aliveGuard.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.warn("stop failed name={} err={}", busName, err->what());
          }
          dismissPlayer(busName);
        });
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("stop dispatch failed name={} err={}", busName, e.what());
    return false;
  }
}

bool MprisService::next(const std::string& busName) { return invokeControl(busName, "Next"); }

bool MprisService::previous(const std::string& busName) { return invokeControl(busName, "Previous"); }

bool MprisService::playPauseActive() {
  const auto active = chooseActivePlayer();
  return active.has_value() && playPause(*active);
}

bool MprisService::playActive() {
  const auto active = chooseActivePlayer();
  return active.has_value() && play(*active);
}

bool MprisService::pauseActive() {
  const auto active = chooseActivePlayer();
  return active.has_value() && pause(*active);
}

bool MprisService::stopActive() {
  const auto active = chooseActivePlayer();
  return active.has_value() && stop(*active);
}

bool MprisService::nextActive() {
  const auto active = chooseActivePlayer();
  return active.has_value() && next(*active);
}

bool MprisService::previousActive() {
  const auto active = chooseActivePlayer();
  return active.has_value() && previous(*active);
}

bool MprisService::seek(const std::string& busName, int64_t offsetUs) {
  const auto it = m_players.find(busName);
  if (it == m_players.end() || !it->second.canSeek) {
    return false;
  }

  const auto proxyIt = m_playerProxies.find(busName);
  if (proxyIt == m_playerProxies.end()) {
    return false;
  }

  try {
    proxyIt->second->callMethodAsync("Seek")
        .onInterface(kMprisPlayerInterface)
        .withArguments(offsetUs)
        .uponReplyInvoke(makeAsyncReplyHandler("seek", busName));
    track(busName).lastSeekCommandAt = std::chrono::steady_clock::now();
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("seek dispatch failed name={} err={}", busName, e.what());
    return false;
  }
}

bool MprisService::setPosition(const std::string& busName, int64_t positionUs) {
  const auto it = m_players.find(busName);
  if (it == m_players.end() || !it->second.canSeek) {
    return false;
  }

  const auto proxyIt = m_playerProxies.find(busName);
  if (proxyIt == m_playerProxies.end()) {
    return false;
  }

  // Use projected position to reduce stale-cache drift for relative-seek fallback.
  // Capture values by value, not iterator references.
  const int64_t currentPositionUs = projectedPositionUs(it->second);
  const bool preferRelativeSeek = it->second.trackId.empty() || busName.contains("spotify");

  auto fallback_seek = [this, busName, currentPositionUs, positionUs] {
    const int64_t offsetUs = positionUs - currentPositionUs;
    if (offsetUs == 0) {
      return true;
    }
    return seek(busName, offsetUs);
  };

  if (preferRelativeSeek) {
    // Some players don't expose track_id consistently; emulate absolute position with Seek.
    kLog.debug("mpris set-position using relative Seek fallback for {}", busName);
    return fallback_seek();
  }

  try {
    proxyIt->second->callMethodAsync("SetPosition")
        .onInterface(kMprisPlayerInterface)
        .withArguments(sdbus::ObjectPath{it->second.trackId}, positionUs)
        .uponReplyInvoke(makeAsyncReplyHandler("set-position", busName));
    track(busName).lastSeekCommandAt = std::chrono::steady_clock::now();
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("set-position dispatch failed name={} err={}, falling back to Seek", busName, e.what());
    return fallback_seek();
  }
}

bool MprisService::setPositionActive(int64_t positionUs) {
  const auto active = chooseActivePlayer();
  return active.has_value() && setPosition(*active, positionUs);
}

bool MprisService::setVolume(const std::string& busName, double volume) {
  if (!std::isfinite(volume)
      || volume < 0.0
      || !setPlayerProperty(busName, "Volume", sdbus::Variant{volume}, "set-volume")) {
    return false;
  }
  auto& player = m_players.at(busName);
  const double previousVolume = player.volume;
  {
    std::scoped_lock lock(m_playerMutex);
    player.volume = volume;
  }
  // An absolute set replaces the ramp target the echo guard compares against. The same value
  // relativeAdjustTarget just stored leaves the hold alone.
  auto& adjust = track(busName).relativeAdjust;
  if (std::abs(static_cast<double>(adjust.target) - volume) > mpris::kVolumeWriteGuardEpsilon) {
    adjust.target = static_cast<float>(volume);
    adjust.lastAt = std::chrono::steady_clock::now();
    adjust.gesture = 0;
  }
  if (previousVolume != volume && m_changeCallback) {
    m_changeCallback();
  }
  return true;
}

bool MprisService::setVolumeActive(double volume) {
  const auto active = chooseActivePlayer();
  return active.has_value() && setVolume(*active, volume);
}

bool MprisService::setShuffle(const std::string& busName, bool shuffle) {
  return setPlayerProperty(busName, "Shuffle", sdbus::Variant{shuffle}, "set-shuffle");
}

bool MprisService::setShuffleActive(bool shuffle) {
  const auto active = chooseActivePlayer();
  return active.has_value() && setShuffle(*active, shuffle);
}

bool MprisService::setLoopStatus(const std::string& busName, const std::string& loopStatus) {
  return mpris::isValidLoopStatus(loopStatus)
      && setPlayerProperty(busName, "LoopStatus", sdbus::Variant{loopStatus}, "set-loop-status");
}

bool MprisService::setLoopStatusActive(const std::string& loopStatus) {
  const auto active = chooseActivePlayer();
  return active.has_value() && setLoopStatus(*active, loopStatus);
}

std::optional<double> MprisService::volume(const std::string& busName) const {
  const auto it = m_players.find(busName);
  if (it == m_players.end()) {
    return std::nullopt;
  }
  return it->second.volume;
}

std::optional<bool> MprisService::shuffle(const std::string& busName) const {
  const auto it = m_players.find(busName);
  if (it == m_players.end()) {
    return std::nullopt;
  }
  return it->second.shuffle;
}

std::optional<bool> MprisService::shuffleActive() const {
  const auto active = chooseActivePlayer();
  return active.has_value() ? shuffle(*active) : std::nullopt;
}

std::optional<std::string> MprisService::loopStatus(const std::string& busName) const {
  const auto it = m_players.find(busName);
  if (it == m_players.end()) {
    return std::nullopt;
  }
  return it->second.loopStatus;
}

std::optional<std::string> MprisService::loopStatusActive() const {
  const auto active = chooseActivePlayer();
  return active.has_value() ? loopStatus(*active) : std::nullopt;
}

bool MprisService::setPinnedPlayerPreference(const std::string& busName) {
  const auto it = m_players.find(busName);
  if (it == m_players.end() || m_policy.isBlacklisted(it->second)) {
    return false;
  }

  {
    std::scoped_lock lock(m_playerMutex);
    m_policy.pinned = busName;
    // Explicitly selecting a player brings it back after a stop-dismissal.
    m_policy.stopped.erase(busName);
  }
  if (m_changeCallback) {
    m_changeCallback();
  }
  return true;
}

void MprisService::clearPinnedPlayerPreference() {
  {
    std::scoped_lock lock(m_playerMutex);
    m_policy.pinned.reset();
  }
  if (m_changeCallback) {
    m_changeCallback();
  }
}

void MprisService::setChangeCallback(std::function<void()> callback) {
  m_changeCallback = std::move(callback);
  if (m_changeCallback && !m_players.empty()) {
    m_changeCallback();
  }
}

std::optional<std::string> MprisService::pinnedPlayerPreference() const { return m_policy.pinned; }

std::optional<std::string> MprisService::chooseActivePlayer() const { return m_policy.choose(m_players, m_tracking); }

void MprisService::setBlacklist(const std::vector<std::string>& blacklist) {
  std::unique_lock lock(m_playerMutex);
  if (!m_policy.setBlacklist(blacklist)) {
    return;
  }
  if (m_policy.pinned.has_value()) {
    const auto it = m_players.find(*m_policy.pinned);
    if (it == m_players.end() || m_policy.isBlacklisted(it->second)) {
      m_policy.pinned.reset();
    }
  }
  lock.unlock();
  if (m_changeCallback) {
    m_changeCallback();
  }
}

const std::vector<std::string>& MprisService::blacklist() const noexcept { return m_policy.blacklist(); }

void MprisService::addOrRefreshPlayer(const std::string& busName) {
  auto [proxyIt, inserted] =
      m_playerProxies.emplace(busName, sdbus::createProxy(m_bus.connection(), sdbus::ServiceName{busName}, kMprisPath));

  if (inserted) {
    proxyIt->second->uponSignal("PropertiesChanged")
        .onInterface(kPropertiesInterface)
        .call([this, busName](
                  const std::string& interface_name, const std::map<std::string, sdbus::Variant>& changed_properties,
                  const std::vector<std::string>& invalidated_properties
              ) {
          if (interface_name == kMprisRootInterface || interface_name == kMprisPlayerInterface) {
            const bool metadataChanged =
                changed_properties.contains("Metadata") || std::ranges::contains(invalidated_properties, "Metadata");
            const bool positionChanged =
                changed_properties.contains("Position") || std::ranges::contains(invalidated_properties, "Position");
            if (positionChanged) {
              track(busName).pendingPositionSignalRefresh = true;
            }
            const auto now = std::chrono::steady_clock::now();
            if (metadataChanged) {
              // Metadata updates often arrive in short bursts (first partial, then full artwork/title payload).
              // Never debounce these or we can get stuck on stale app/logo art after rapid stream switches.
              track(busName).lastPropertiesUpdate = now;
              addOrRefreshPlayer(busName);
              return;
            }

            auto& lastUpdate = track(busName).lastPropertiesUpdate;
            if (lastUpdate.has_value() && now - *lastUpdate < kPropertiesDebounceWindow) {
              // Debounce bursts to one trailing refresh at the window end.
              auto& timerId = track(busName).propertiesRefreshTimer;
              if (!TimerManager::instance().active(timerId)) {
                const std::weak_ptr<void> aliveGuard = m_aliveGuard;
                const auto remaining =
                    std::chrono::ceil<std::chrono::milliseconds>(kPropertiesDebounceWindow - (now - *lastUpdate));
                timerId = TimerManager::instance().start(timerId, remaining, [this, aliveGuard, busName] {
                  if (aliveGuard.expired()) {
                    return;
                  }
                  track(busName).propertiesRefreshTimer = {};
                  track(busName).lastPropertiesUpdate = std::chrono::steady_clock::now();
                  addOrRefreshPlayer(busName);
                });
              }
              return;
            }
            track(busName).lastPropertiesUpdate = now;
            addOrRefreshPlayer(busName);
          }
        });

    proxyIt->second->uponSignal("Seeked").onInterface(kMprisPlayerInterface).call([this, busName](int64_t posUs) {
      auto playerIt = m_players.find(busName);
      if (playerIt == m_players.end()) {
        return;
      }
      auto& tracking = track(busName);
      {
        std::scoped_lock lock(m_playerMutex);
        const auto positionUs =
            mpris::evaluateSeeked(playerIt->second, tracking, posUs, std::chrono::steady_clock::now());
        if (!positionUs.has_value()) {
          return;
        }
        playerIt->second.positionUs = *positionUs;
      }
      if (m_changeCallback) {
        m_changeCallback();
      }
    });
  }

  const bool hadPositionSignal = track(busName).pendingPositionSignalRefresh;
  track(busName).pendingPositionSignalRefresh = false;

  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
  try {
    proxyIt->second->callMethodAsync("GetAll")
        .onInterface(kPropertiesInterface)
        .withArguments(std::string{kMprisRootInterface})
        .uponReplyInvoke([this, aliveGuard, busName, hadPositionSignal](
                             std::optional<sdbus::Error> rootErr, // NOLINT(performance-unnecessary-value-param)
                             std::map<std::string, sdbus::Variant> rootProps
                         ) {
          if (aliveGuard.expired()) {
            return;
          }

          auto proxyLookup = m_playerProxies.find(busName);
          if (proxyLookup == m_playerProxies.end()) {
            return;
          }

          try {
            proxyLookup->second->callMethodAsync("GetAll")
                .onInterface(kPropertiesInterface)
                .withArguments(std::string{kMprisPlayerInterface})
                .uponReplyInvoke([this, aliveGuard, busName, hadPositionSignal, rootErr,
                                  rootProps = std::move(rootProps)](
                                     std::optional<sdbus::Error>
                                         playerErr, // NOLINT(performance-unnecessary-value-param)

                                     std::map<std::string, sdbus::Variant> playerProps
                                 ) {
                  if (aliveGuard.expired()) {
                    return;
                  }

                  const bool rootFailed = rootErr.has_value();
                  const bool playerFailed = playerErr.has_value();
                  const bool hadFullRefreshFailure = rootFailed && playerFailed;

                  // Track full-properties fetch failures and give up after threshold.
                  if (hadFullRefreshFailure) {
                    int& failureCount = track(busName).propertiesFailures;
                    ++failureCount;

                    if (failureCount == kPlayerPropertiesFailureThreshold) {
                      kLog.warn("player properties refresh disabled after {} failures name={}", failureCount, busName);
                      // Cancel the timer to stop polling this player
                      auto& resyncTimer = track(busName).positionResyncTimer;
                      TimerManager::instance().cancel(resyncTimer);
                      resyncTimer = 0;
                      return;
                    }

                    if (failureCount > kPlayerPropertiesFailureThreshold) {
                      return;
                    }

                    if (failureCount > 1) {
                      // Keep the first failure on the normal retry cadence before backing off.
                      // Apply exponential backoff
                      auto& backoff = track(busName).propertiesRefreshBackoff;
                      if (backoff.count() == 0) {
                        backoff = kPositionRetryInitialBackoff;
                      } else {
                        backoff = std::min(backoff * 2, kPositionRetryMaxBackoff);
                      }
                      kLog.debug(
                          "player properties refresh backoff failures={} interval={}ms name={}", failureCount,
                          backoff.count(), busName
                      );
                    }
                  }

                  if (playerFailed) {
                    if (rootFailed) {
                      kLog.warn("player hydration failed (both interfaces) name={}", busName);
                    } else {
                      kLog.warn("player hydration failed (player interface) name={}", busName);
                    }
                    if (m_players.contains(busName)) {
                      removePlayerCacheEntry(busName);
                    }
                    m_discovery.scheduleRecovery();
                    return;
                  }

                  std::map<std::string, sdbus::Variant> effectiveRootProps;
                  if (!rootFailed) {
                    effectiveRootProps = rootProps;
                  }

                  std::map<std::string, sdbus::Variant> effectivePlayerProps;
                  if (!playerFailed) {
                    effectivePlayerProps = std::move(playerProps);
                  }

                  const MprisPlayerInfo info = mpris::readPlayerInfo(busName, effectiveRootProps, effectivePlayerProps);
                  if (!mpris::hasStrongNowPlayingMetadata(info)) {
                    removePlayerCacheEntry(busName);
                    return;
                  }
                  applyPlayerSnapshot(busName, info, hadPositionSignal, hadFullRefreshFailure);
                });
          } catch (const sdbus::Error& e) {
            kLog.warn("player query failed name={} err={}", busName, e.what());
            m_discovery.scheduleRecovery();
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("player query failed name={} err={}", busName, e.what());
    m_discovery.scheduleRecovery();
  }
}

void MprisService::applyPlayerSnapshot(
    const std::string& busName, const MprisPlayerInfo& info, bool hadPositionSignal, bool hadFullRefreshFailure
) {
  m_discovery.resetRecoveryBackoff();
  if (!hadFullRefreshFailure) {
    track(busName).propertiesFailures = 0;
    track(busName).propertiesRefreshBackoff = {};
  }
  const auto now = std::chrono::steady_clock::now();
  auto& tracking = track(busName);
  std::unique_lock lock(m_playerMutex);
  bool clearedPinnedPlayerPreference = false;
  const auto existing = m_players.find(busName);
  const bool becamePlaying =
      info.playbackStatus == "Playing" && (existing == m_players.end() || existing->second.playbackStatus != "Playing");
  const bool transitionedFromPlaying =
      info.playbackStatus != "Playing" && existing != m_players.end() && existing->second.playbackStatus == "Playing";
  const auto hasOtherPlayingPlayer = [this, &busName] {
    return std::ranges::any_of(m_players, [&](const auto& entry) {
      const auto& [otherBusName, player] = entry;
      return otherBusName != busName && !m_policy.isBlacklisted(player) && player.playbackStatus == "Playing";
    });
  };

  if (info.playbackStatus == "Playing") {
    m_policy.stopped.erase(busName);
    if (becamePlaying && m_policy.pinned.has_value() && *m_policy.pinned != busName) {
      const auto pinnedIt = m_players.find(*m_policy.pinned);
      if (pinnedIt != m_players.end() && pinnedIt->second.playbackStatus != "Playing") {
        m_policy.pinned.reset();
        clearedPinnedPlayerPreference = true;
      }
    }
    if (becamePlaying) {
      m_policy.lastActive = busName;
      tracking.lastPlayingUpdate = now;
    }
  } else if (transitionedFromPlaying) {
    m_policy.lastActive = busName;
    if (m_policy.pinned.has_value() && *m_policy.pinned == busName && hasOtherPlayingPlayer()) {
      m_policy.pinned.reset();
      clearedPinnedPlayerPreference = true;
    }
  }
  if (mpris::hasStrongNowPlayingMetadata(info)) {
    tracking.lastStrongMetadataUpdate = now;
  }

  if (existing == m_players.end()) {
    m_players.emplace(busName, mpris::initialSnapshot(info, tracking, hadPositionSignal, now));
    lock.unlock();
    if (m_changeCallback) {
      m_changeCallback();
    }

    if (info.playbackStatus != "Stopped" || info.positionUs > 0) {
      const std::weak_ptr<void> aliveGuard = m_aliveGuard;
      DeferredCall::callLater([this, aliveGuard, busName] {
        if (aliveGuard.expired()) {
          return;
        }
        refreshPlayerPosition(busName, true);
      });
      if (shouldRetryPropertiesRefresh(busName)) {
        schedulePositionRefreshRetry(busName, kPositionRetryInterval, true);
      }
    }
    return;
  }

  if (existing->second != info) {
    const MprisPlayerInfo previous_info = existing->second;
    const auto mergedSnapshot = mpris::mergeSnapshot(previous_info, info, tracking, hadPositionSignal, now);
    const MprisPlayerInfo& merged = mergedSnapshot.info;
    const bool rateChanged = mergedSnapshot.rateChanged;
    existing->second = merged;
    lock.unlock();

    const bool trackChanged = previous_info.title != merged.title
        || previous_info.album != merged.album
        || previous_info.artists != merged.artists
        || previous_info.artUrl != merged.artUrl
        || previous_info.sourceUrl != merged.sourceUrl
        || previous_info.trackId != merged.trackId
        || previous_info.lengthUs != merged.lengthUs;
    const bool significantChanged = trackChanged
        || rateChanged
        || previous_info.identity != merged.identity
        || previous_info.playbackStatus != merged.playbackStatus
        || previous_info.volume != merged.volume
        || previous_info.loopStatus != merged.loopStatus
        || previous_info.shuffle != merged.shuffle
        || previous_info.canGoPrevious != merged.canGoPrevious
        || previous_info.canGoNext != merged.canGoNext
        || previous_info.canPlay != merged.canPlay
        || previous_info.canPause != merged.canPause
        || previous_info.canSeek != merged.canSeek;

    if (trackChanged || previous_info.playbackStatus != merged.playbackStatus || rateChanged) {
      const std::weak_ptr<void> aliveGuard = m_aliveGuard;
      DeferredCall::callLater([this, aliveGuard, busName] {
        if (aliveGuard.expired()) {
          return;
        }
        refreshPlayerPosition(busName, true);
      });
      if (shouldRetryPropertiesRefresh(busName)) {
        schedulePositionRefreshRetry(busName, kPositionRetryInterval, true);
      }
    }

    if ((significantChanged || clearedPinnedPlayerPreference) && m_changeCallback) {
      m_changeCallback();
    }
  }
}

void MprisService::removePlayerCacheEntry(const std::string& busName) {
  const bool hadPlayer = m_players.contains(busName);

  clearPlayerState(busName);

  if (!hadPlayer) {
    return;
  }

  if (m_changeCallback) {
    m_changeCallback();
  }
}

void MprisService::clearPlayerState(const std::string& busName) {
  std::scoped_lock lock(m_playerMutex);
  m_players.erase(busName);
  if (const auto it = m_tracking.find(busName); it != m_tracking.end()) {
    TimerManager::instance().cancel(it->second.positionResyncTimer);
    TimerManager::instance().cancel(it->second.propertiesRefreshTimer);
    m_tracking.erase(it);
  }
  if (m_policy.lastActive == busName) {
    m_policy.lastActive.clear();
  }
  m_policy.stopped.erase(busName);
}

void MprisService::removePlayer(const std::string& busName) {

  if (!m_players.contains(busName) && !m_playerProxies.contains(busName)) {
    return;
  }

  clearPlayerState(busName);
  m_playerProxies.erase(busName);
  if (m_changeCallback) {
    m_changeCallback();
  }

  // Name-owner churn can race with our own cache updates. Re-run discovery
  // on the next loop tick so transient gaps do not leave media UI empty.
  m_discovery.scheduleRecovery();
}

bool MprisService::cycleActivePlayer(int direction) {
  const std::vector<MprisPlayerInfo> players = listPlayers();
  if (players.empty()) {
    return false;
  }

  const auto active = chooseActivePlayer();
  std::size_t targetIndex = direction >= 0 ? 0 : players.size() - 1;
  if (active.has_value()) {
    for (std::size_t i = 0; i < players.size(); ++i) {
      if (players[i].busName != *active) {
        continue;
      }
      targetIndex = direction >= 0 ? (i + 1) % players.size() : (i + players.size() - 1) % players.size();
      break;
    }
  }

  return setPinnedPlayerPreference(players[targetIndex].busName);
}

bool MprisService::invokeControl(const std::string& busName, const char* methodName, bool resumes) {
  const auto it = m_players.find(busName);
  if (it == m_players.end() || !canInvoke(it->second, methodName)) {
    return false;
  }
  if (resumes) {
    std::scoped_lock lock(m_playerMutex);
    m_policy.stopped.erase(busName);
  }
  const auto proxyIt = m_playerProxies.find(busName);
  if (proxyIt == m_playerProxies.end()) {
    return false;
  }

  const std::string method{methodName}; // Capture as owned string, not dangling pointer
  try {
    proxyIt->second->callMethodAsync(method.c_str())
        .onInterface(kMprisPlayerInterface)
        .uponReplyInvoke(makeAsyncReplyHandler(std::format("control {}", method), busName));
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("control dispatch failed name={} method={} err={}", busName, method, e.what());
    return false;
  }
}

bool MprisService::setPlayerProperty(
    const std::string& busName, const char* property, sdbus::Variant value, const char* op
) {
  if (!m_players.contains(busName)) {
    return false;
  }
  const auto proxyIt = m_playerProxies.find(busName);
  if (proxyIt == m_playerProxies.end()) {
    return false;
  }
  try {
    proxyIt->second->callMethodAsync("Set")
        .onInterface(kPropertiesInterface)
        .withArguments(std::string{kMprisPlayerInterface}, std::string{property}, std::move(value))
        .uponReplyInvoke(makeAsyncReplyHandler(op, busName));
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("{} dispatch failed name={} err={}", op, busName, e.what());
    return false;
  }
}

bool MprisService::canInvoke(const MprisPlayerInfo& player, const char* methodName) const {
  const std::string_view method{methodName};
  if (method == "PlayPause") {
    return player.canPlay || player.canPause;
  }
  if (method == "Play") {
    return player.canPlay;
  }
  if (method == "Pause") {
    return player.canPause;
  }
  if (method == "Stop") {
    return player.canControl;
  }
  if (method == "Next") {
    return player.canGoNext;
  }
  if (method == "Previous") {
    return player.canGoPrevious;
  }
  return false;
}

void MprisService::dismissPlayer(const std::string& busName) {
  // Reached from the async Stop reply; the player may be gone by now. Bus names
  // are well-known and recur across app restarts, so a stale entry would hide a
  // relaunched player.
  if (busName.empty() || !m_players.contains(busName)) {
    return;
  }

  const auto previousActive = activePlayer();
  {
    std::scoped_lock lock(m_playerMutex);
    m_policy.stopped.insert(busName);
    if (m_policy.lastActive == busName) {
      m_policy.lastActive.clear();
    }
  }

  if (previousActive.has_value() && previousActive->busName == busName && m_changeCallback) {
    m_changeCallback();
  }
}

float MprisService::relativeAdjustTarget(
    const std::string& busName, int gesture, float baseStep, float direction, float current, float maxVolume
) {
  const auto now = std::chrono::steady_clock::now();
  auto& relativeAdjust = track(busName).relativeAdjust;
  const bool held = relativeAdjust.gesture == gesture && (now - relativeAdjust.lastAt) <= kVolumeHoldWindow;

  if (held && (now - relativeAdjust.lastAt) < kVolumeHoldMinIpcInterval) {
    return relativeAdjust.target;
  }

  relativeAdjust.gesture = gesture;
  relativeAdjust.lastAt = now;

  if (!held) {
    // Isolated tap or new gesture: a fixed, granular step from the live volume.
    relativeAdjust.target = std::clamp(current + direction * baseStep, 0.0F, maxVolume);
    return relativeAdjust.target;
  }

  // Held: advance the gesture-local target by a flat baseStep on every event, relying on
  // the gesture-local target accumulator to bypass asynchronous read-back echoes.
  relativeAdjust.target = std::clamp(relativeAdjust.target + direction * baseStep, 0.0F, maxVolume);
  return relativeAdjust.target;
}

bool MprisService::adjustVolumeActive(float step, float direction) {
  const auto active = chooseActivePlayer();
  if (!active.has_value()) {
    return false;
  }
  const auto current = volume(*active);
  if (!current.has_value()) {
    return false;
  }
  const double newVolume = relativeAdjustTarget(
      *active, static_cast<int>(direction), step, direction, static_cast<float>(*current),
      std::max(1.0F, static_cast<float>(*current))
  );
  return setVolume(*active, newVolume);
}
