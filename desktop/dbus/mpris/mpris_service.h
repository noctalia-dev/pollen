#pragma once

#include "core/timer_manager.h"
#include "dbus/mpris/mpris_metadata.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class SessionBus;

namespace sdbus {
  class Error;
  class IProxy;
  class Variant;
} // namespace sdbus

class MprisService {
public:
  explicit MprisService(SessionBus& bus);

  const std::unordered_map<std::string, MprisPlayerInfo>& players() const noexcept;
  std::vector<MprisPlayerInfo> listPlayers() const;
  std::optional<MprisPlayerInfo> activePlayer() const;
  void refreshPlayers();
  // Switches the active player to the next (+1) or previous (-1) one, pinning it.
  bool cycleActivePlayer(int direction);
  // Relative volume step on the active player; a held key or wheel accelerates through a
  // gesture-local target instead of the echoed read-back.
  bool adjustVolumeActive(float step, float direction);

  bool playPause(const std::string& busName);
  bool play(const std::string& busName);
  bool pause(const std::string& busName);
  bool stop(const std::string& busName);
  bool next(const std::string& busName);
  bool previous(const std::string& busName);
  bool playPauseActive();
  bool playActive();
  bool pauseActive();
  bool stopActive();
  bool nextActive();
  bool previousActive();
  bool seek(const std::string& busName, int64_t offsetUs);
  bool setPosition(const std::string& busName, int64_t positionUs);
  bool setPositionActive(int64_t positionUs);
  bool setVolume(const std::string& busName, double volume);
  bool setVolumeActive(double volume);
  bool setShuffle(const std::string& busName, bool shuffle);
  bool setShuffleActive(bool shuffle);
  bool setLoopStatus(const std::string& busName, const std::string& loopStatus);
  bool setLoopStatusActive(const std::string& loopStatus);
  std::optional<int64_t> position(const std::string& busName) const;
  std::optional<int64_t> positionActive() const;
  std::optional<double> volume(const std::string& busName) const;
  std::optional<double> volumeActive() const;
  std::optional<bool> shuffle(const std::string& busName) const;
  std::optional<bool> shuffleActive() const;
  std::optional<std::string> loopStatus(const std::string& busName) const;
  std::optional<std::string> loopStatusActive() const;

  bool setPinnedPlayerPreference(const std::string& busName);
  void clearPinnedPlayerPreference();
  void setBlacklist(const std::vector<std::string>& blacklist);
  void setChangeCallback(std::function<void()> callback);
  // Fires after a position sample re-anchors a player's projected position (sample time, value or
  // authority). Not every sample raises the change callback, and one that does raises it before the
  // sample time is recorded, so consumers that project positions themselves listen here too.
  void setPositionSampleCallback(std::function<void()> callback);
  std::optional<std::string> pinnedPlayerPreference() const;
  const std::vector<std::string>& blacklist() const noexcept;

private:
  void registerBusSignals();
  void discoverPlayers();
  void scheduleDiscoveryDrain();
  void scheduleStartupRediscovery();
  void scheduleRecoveryDiscovery();
  void addOrRefreshPlayer(const std::string& busName);
  void applyPlayerSnapshot(
      const std::string& busName, const MprisPlayerInfo& info, bool hadPositionSignal, bool hadFullRefreshFailure
  );
  bool shouldRetryPropertiesRefresh(const std::string& busName) const;
  std::chrono::milliseconds propertiesRefreshRetryInterval(
      const std::string& busName, std::chrono::milliseconds fallback, bool usePropertiesBackoff
  ) const;
  void schedulePositionRefreshRetry(
      const std::string& busName, std::chrono::milliseconds fallback, bool usePropertiesBackoff
  );
  void refreshPlayerPosition(const std::string& busName, bool notifyChange);
  void applyPositionSample(const std::string& busName, int64_t rawPositionUs, bool notifyChange);
  void clearPlayerState(const std::string& busName);
  void removePlayer(const std::string& busName);
  void removePlayerCacheEntry(const std::string& busName);
  MprisPlayerInfo projectedPlayerInfo(const MprisPlayerInfo& player) const;
  std::int64_t projectedPositionUs(const MprisPlayerInfo& player) const;
  std::optional<std::string> chooseActivePlayer() const;
  bool isBlacklisted(const MprisPlayerInfo& player) const;
  std::function<void(std::optional<sdbus::Error>)> makeAsyncReplyHandler(std::string op, std::string busName);
  std::function<void(std::optional<sdbus::Error>)>
  makeAsyncReplyHandler(std::string op, std::string busName, std::string_view method);
  [[nodiscard]] bool callPlayerMethod(const std::string& busName, const char* methodName);
  bool canInvoke(const MprisPlayerInfo& player, const char* methodName) const;
  void dismissPlayer(const std::string& busName);

  /// @see PipeWireService::relativeAdjustTarget
  float relativeAdjustTarget(
      const std::string& busName, int gesture, float baseStep, float direction, float current, float maxVolume
  );
  struct RelativeAdjust {
    std::chrono::steady_clock::time_point lastAt;
    float target = 0.0F;
    int gesture = 0;
  };
  std::unordered_map<std::string, RelativeAdjust> m_relativeAdjust;

  SessionBus& m_bus;
  std::shared_ptr<void> m_aliveGuard = std::make_shared<int>(0);
  std::unique_ptr<sdbus::IProxy> m_dbusProxy;
  std::unordered_map<std::string, std::unique_ptr<sdbus::IProxy>> m_playerProxies;
  std::unordered_map<std::string, MprisPlayerInfo> m_players;
  std::unordered_map<std::string, std::string> m_logicalTrackSignatures;
  std::unordered_map<std::string, std::int64_t> m_positionOffsetsUs;
  std::unordered_map<std::string, std::uint64_t> m_positionResyncTimers;
  std::unordered_map<std::string, bool> m_pendingPositionSignalRefresh;
  std::unordered_map<std::string, bool> m_hasAuthoritativePositionSample;
  std::unordered_map<std::string, std::chrono::steady_clock::time_point> m_lastLogicalTrackChangeAt;
  std::unordered_map<std::string, std::int64_t> m_previousTrackRawPositionUs;
  std::unordered_map<std::string, std::chrono::steady_clock::time_point> m_lastSeekCommandAt;
  std::unordered_map<std::string, std::chrono::steady_clock::time_point> m_recentNoSignalPauseAt;
  std::unordered_map<std::string, std::int64_t> m_pendingPositionCandidateUs;
  std::unordered_map<std::string, int> m_pendingPositionCandidateMatches;
  std::unordered_map<std::string, std::chrono::steady_clock::time_point> m_pendingPositionCandidateAt;
  std::unordered_map<std::string, std::chrono::steady_clock::time_point> m_lastPositionSampleAt;
  std::unordered_map<std::string, std::chrono::steady_clock::time_point> m_lastPropertiesUpdate;
  std::unordered_map<std::string, TimerManager::TimerId> m_propertiesRefreshTimers;
  std::unordered_map<std::string, std::chrono::steady_clock::time_point> m_lastPlayingUpdate;
  std::unordered_map<std::string, std::chrono::steady_clock::time_point> m_lastStrongMetadataUpdate;
  std::unordered_map<std::string, int> m_playerPropertiesFailures;
  std::unordered_map<std::string, std::chrono::milliseconds> m_playerPropertiesRefreshBackoffMs;
  std::unordered_set<std::string> m_stoppedPlayers;
  std::deque<std::string> m_pendingDiscoveryBusNames;
  std::string m_lastActivePlayer;
  std::optional<std::string> m_pinnedPlayerPreference;
  std::vector<std::string> m_blacklist;
  std::function<void()> m_changeCallback;
  std::function<void()> m_positionSampleCallback;
  int m_startupRediscoveryPassesRemaining = 4;
  Timer m_recoveryTimer;
  std::chrono::milliseconds m_recoveryBackoffMs{500};
  bool m_discoveryDrainScheduled = false;
};
