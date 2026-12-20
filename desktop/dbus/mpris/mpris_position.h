#pragma once

#include "core/timer_manager.h"
#include "dbus/mpris/mpris_metadata.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

namespace mpris {

  using TimePoint = std::chrono::steady_clock::time_point;

  // Window after a local seek during which a paused position jump is expected.
  inline constexpr auto kSeekPauseGraceWindow = std::chrono::milliseconds{1500};
  // Largest paused same-track jump treated as jitter rather than a real move.
  inline constexpr std::int64_t kPausedSameTrackPositionJumpToleranceUs = 3'000'000;
  // How far a raw position may sit from the previous track's last raw position and still be read
  // as that track continuing (players that report the new track before resetting Position).
  inline constexpr std::int64_t kPreviousTrackContinuationSlackUs = 15'000'000;
  inline constexpr auto kNoSignalPauseRecoveryWindow = std::chrono::milliseconds{6000};
  inline constexpr std::int64_t kPauseRecoveryMinJumpUs = 10'000'000;

  struct RelativeAdjust {
    std::chrono::steady_clock::time_point lastAt;
    float target = 0.0F;
    int gesture = 0;
  };

  // Per-player bookkeeping for position tracking, property refresh and volume writes, keyed by
  // bus name alongside the player snapshot and dropped with it.
  struct PlayerTracking {
    using TimePoint = std::chrono::steady_clock::time_point;
    std::optional<std::string> trackSignature;
    std::optional<std::int64_t> positionOffsetUs;
    TimerManager::TimerId positionResyncTimer = 0;
    TimerManager::TimerId propertiesRefreshTimer = 0;
    bool pendingPositionSignalRefresh = false;
    bool hasAuthoritativePositionSample = false;
    std::optional<TimePoint> lastLogicalTrackChangeAt;
    std::optional<std::int64_t> previousTrackRawPositionUs;
    std::optional<TimePoint> lastSeekCommandAt;
    std::optional<TimePoint> recentNoSignalPauseAt;
    std::optional<std::int64_t> pendingPositionCandidateUs;
    int pendingPositionCandidateMatches = 0;
    std::optional<TimePoint> pendingPositionCandidateAt;
    std::optional<TimePoint> lastPositionSampleAt;
    std::optional<TimePoint> lastPropertiesUpdate;
    std::optional<TimePoint> lastPlayingUpdate;
    std::optional<TimePoint> lastStrongMetadataUpdate;
    int propertiesFailures = 0;
    std::chrono::milliseconds propertiesRefreshBackoff{0}; // 0 until the first backed-off failure
    RelativeAdjust relativeAdjust;
  };

  enum class SampleAction : std::uint8_t {
    Ignore,      // keep the current position
    ResetToZero, // the sample still belongs to the previous track; show 0
    Accept,      // set positionUs
  };

  enum class SampleRetry : std::uint8_t {
    None,
    Position,  // re-read Position on the normal (backed-off) cadence
    Candidate, // re-read soon to confirm a candidate sample
  };

  struct SampleResult {
    SampleAction action = SampleAction::Ignore;
    std::int64_t positionUs = 0;
    SampleRetry retry = SampleRetry::None;
  };

  // Decides what a raw Position sample means for `player`, updating `tracking` (offset rebase,
  // candidate confirmation, authoritative-sample state). Players report stale positions around track
  // changes and pauses, so a sample is only accepted once it is plausible or confirmed.
  [[nodiscard]] SampleResult evaluatePositionSample(
      const MprisPlayerInfo& player, PlayerTracking& tracking, std::int64_t rawPositionUs, TimePoint now
  );

  // Applies a Seeked signal to `tracking`; returns the new position, or nullopt to ignore it.
  [[nodiscard]] std::optional<std::int64_t>
  evaluateSeeked(const MprisPlayerInfo& player, PlayerTracking& tracking, std::int64_t posUs, TimePoint now);

  // Position to show at `now`: the last accepted sample advanced by playback rate while playing,
  // clamped to the track length.
  [[nodiscard]] std::int64_t
  projectPositionUs(const MprisPlayerInfo& player, const PlayerTracking& tracking, TimePoint now);

  [[nodiscard]] inline std::int64_t scaleDurationUs(std::int64_t durationUs, double factor) {
    return static_cast<std::int64_t>(std::llround(static_cast<double>(durationUs) * factor));
  }

} // namespace mpris
