#include "dbus/mpris/mpris_position.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {

  constexpr auto kRecentTrackChangeGuardWindow = std::chrono::milliseconds{8000};
  constexpr auto kRecentTrackChangeSlack = std::chrono::milliseconds{750};
  constexpr auto kPositionCandidateMatchWindow = std::chrono::milliseconds{2500};
  constexpr std::int64_t kPositionCandidateToleranceUs = 1500000;
  constexpr std::int64_t kPositionCandidateMinProgressUs = 250000;
  constexpr std::int64_t kStaleRebaseClearSlackUs = 5000000;
  constexpr auto kInitialPositionProjectionGraceWindow = std::chrono::milliseconds{1250};
  constexpr std::int64_t kInitialPositionProjectionGraceCeilingUs = 5000000;
  constexpr std::int64_t kTrackLengthPositionSlackUs = 5000000;

  bool isPlausibleTrackPosition(std::int64_t positionUs, std::int64_t lengthUs) {
    return lengthUs <= 0 || positionUs <= lengthUs + kTrackLengthPositionSlackUs;
  }

} // namespace

namespace mpris {

  SampleResult
  evaluatePositionSample(const MprisPlayerInfo& player, PlayerTracking& t, std::int64_t rawPositionUs, TimePoint now) {
    auto& lastSeekAt = t.lastSeekCommandAt;
    const bool recentLocalSeek = lastSeekAt.has_value() && now - *lastSeekAt <= kSeekPauseGraceWindow;
    auto& offset = t.positionOffsetUs;
    std::int64_t offsetUs = offset.has_value() ? *offset : 0;
    std::int64_t normalizedUs = std::max<std::int64_t>(0, rawPositionUs - offsetUs);
    const bool hadAuthoritativeSample = t.hasAuthoritativePositionSample;
    const auto& trackChangeAt = t.lastLogicalTrackChangeAt;
    const bool guardingRecentTrackChange =
        trackChangeAt.has_value() && now - *trackChangeAt < kRecentTrackChangeGuardWindow;
    const std::int64_t elapsedSinceTrackChangeUs = trackChangeAt.has_value()
        ? std::chrono::duration_cast<std::chrono::microseconds>(now - *trackChangeAt).count()
        : 0;
    const double currentRate = player.rate;
    const double absRate = std::abs(currentRate);
    const double expandedRate = std::max(1.0, absRate);
    const auto maxPlausibleTrackPositionUs = scaleDurationUs(elapsedSinceTrackChangeUs, expandedRate)
        + std::chrono::duration_cast<std::chrono::microseconds>(kRecentTrackChangeSlack).count();
    auto& previousTrackRaw = t.previousTrackRawPositionUs;
    const bool hasPreviousTrackContext = previousTrackRaw.has_value();
    const bool looksLikePreviousTrackContinuation =
        hasPreviousTrackContext && std::llabs(rawPositionUs - *previousTrackRaw) <= kPreviousTrackContinuationSlackUs;

    if (offsetUs > 0 && !hasPreviousTrackContext && rawPositionUs + kStaleRebaseClearSlackUs < offsetUs) {
      offset = 0;
      offsetUs = 0;
      normalizedUs = rawPositionUs;
    }

    if (!hadAuthoritativeSample
        && trackChangeAt.has_value()
        && offsetUs > 0
        && rawPositionUs + kStaleRebaseClearSlackUs < offsetUs) {
      offset = 0;
      normalizedUs = rawPositionUs;
    }

    if (!hadAuthoritativeSample
        && trackChangeAt.has_value()
        && player.playbackStatus != "Stopped"
        && rawPositionUs > 5'000'000
        && normalizedUs > maxPlausibleTrackPositionUs
        && looksLikePreviousTrackContinuation) {
      // Still the previous track: rebase onto it and show 0 until a sample for the new track lands.
      offset = rawPositionUs;
      return {
          .action = SampleAction::ResetToZero,
          .retry = player.playbackStatus != "Stopped" ? SampleRetry::Position : SampleRetry::None,
      };
    }

    bool authoritativeSample = false;
    if (normalizedUs > 0) {
      if (guardingRecentTrackChange) {
        authoritativeSample = normalizedUs <= maxPlausibleTrackPositionUs;
      } else {
        authoritativeSample = true;
      }
    } else if (player.playbackStatus != "Playing") {
      authoritativeSample = hadAuthoritativeSample;
    }

    if (!authoritativeSample
        && !hadAuthoritativeSample
        && trackChangeAt.has_value()
        && player.playbackStatus != "Stopped"
        && normalizedUs > maxPlausibleTrackPositionUs
        && rawPositionUs > 5'000'000
        && hasPreviousTrackContext
        && !looksLikePreviousTrackContinuation) {
      authoritativeSample = true;
    }

    if (!t.pendingPositionSignalRefresh
        && normalizedUs == 0
        && player.positionUs > 0
        && player.playbackStatus != "Stopped") {
      return {};
    }

    if (hadAuthoritativeSample && player.playbackStatus == "Paused" && normalizedUs > 0) {
      auto& pauseAt = t.recentNoSignalPauseAt;
      const bool recoveringRecentPause = pauseAt.has_value() && now - *pauseAt <= kNoSignalPauseRecoveryWindow;
      const std::int64_t pausedJumpUs = std::llabs(normalizedUs - player.positionUs);
      if (recoveringRecentPause) {
        if (recentLocalSeek) {
          // A paused seek can legitimately jump without implying playback resumed.
        } else if (pausedJumpUs < kPauseRecoveryMinJumpUs) {
          return {};
        } else {
          pauseAt.reset();
        }
      } else if (!recentLocalSeek && pausedJumpUs < kPausedSameTrackPositionJumpToleranceUs) {
        return {};
      }
    }

    if (!hadAuthoritativeSample && !authoritativeSample && normalizedUs > 0) {
      auto& candidate = t.pendingPositionCandidateUs;
      auto& candidateAt = t.pendingPositionCandidateAt;
      const bool candidateFresh = candidateAt.has_value() && now - *candidateAt <= kPositionCandidateMatchWindow;

      const auto candidateToleranceUs = (player.playbackStatus == "Playing")
          ? scaleDurationUs(kPositionCandidateToleranceUs, expandedRate)
          : kPositionCandidateToleranceUs;

      bool candidateMatches =
          candidate.has_value() && candidateFresh && std::llabs(*candidate - normalizedUs) <= candidateToleranceUs;

      if (candidateMatches && player.playbackStatus == "Playing") {
        const auto elapsedSinceCandidateUs =
            std::chrono::duration_cast<std::chrono::microseconds>(now - *candidateAt).count();
        const std::int64_t directionalProgressUs =
            (currentRate >= 0.0) ? (normalizedUs - *candidate) : (*candidate - normalizedUs);
        const auto maxExpectedProgressUs = scaleDurationUs(elapsedSinceCandidateUs, expandedRate)
            + std::chrono::duration_cast<std::chrono::microseconds>(kRecentTrackChangeSlack).count();
        const auto minExpectedProgressUs = scaleDurationUs(kPositionCandidateMinProgressUs, std::min(1.0, absRate));

        if (directionalProgressUs >= 0 && directionalProgressUs < minExpectedProgressUs) {
          // Media is progressing in the expected direction, but hasn't accumulated enough delta yet (e.g. slow
          // playback).
          return {.retry = SampleRetry::Candidate};
        }

        candidateMatches =
            directionalProgressUs >= minExpectedProgressUs && directionalProgressUs <= maxExpectedProgressUs;
      }

      if (!candidateMatches) {
        t.pendingPositionCandidateUs = normalizedUs;
        t.pendingPositionCandidateMatches = 0;
        t.pendingPositionCandidateAt = now;
        return {.retry = player.playbackStatus == "Playing" ? SampleRetry::Candidate : SampleRetry::None};
      }

      if (guardingRecentTrackChange && player.playbackStatus == "Playing") {
        int& matchCount = t.pendingPositionCandidateMatches;
        ++matchCount;
        if (matchCount < 2) {
          t.pendingPositionCandidateUs = normalizedUs;
          t.pendingPositionCandidateAt = now;
          return {.retry = SampleRetry::Candidate};
        }
      }

      authoritativeSample = true;
    }

    if (!authoritativeSample) {
      const bool waitingForFirstSample = player.playbackStatus == "Playing" && !t.hasAuthoritativePositionSample;
      return {.retry = waitingForFirstSample ? SampleRetry::Position : SampleRetry::None};
    }

    t.lastPositionSampleAt = now;
    t.hasAuthoritativePositionSample = true;
    t.pendingPositionCandidateUs = {};
    t.pendingPositionCandidateMatches = {};
    t.pendingPositionCandidateAt = {};
    return {.action = SampleAction::Accept, .positionUs = normalizedUs};
  }

  std::int64_t projectPositionUs(const MprisPlayerInfo& player, const PlayerTracking& t, TimePoint now) {
    if (player.playbackStatus == "Stopped") {
      return 0;
    }

    const bool hasAuthoritativeSample = t.hasAuthoritativePositionSample;
    std::int64_t projectedUs = std::max<std::int64_t>(0, player.positionUs);
    if (!hasAuthoritativeSample && player.playbackStatus == "Playing") {
      projectedUs = 0;
    }

    if (player.playbackStatus == "Playing" && hasAuthoritativeSample) {
      if (const auto& lastSampleAt = t.lastPositionSampleAt; lastSampleAt.has_value()) {
        const auto& trackChangeAt = t.lastLogicalTrackChangeAt;
        const bool inInitialTrackWindow =
            trackChangeAt.has_value() && now - *trackChangeAt <= kRecentTrackChangeGuardWindow;
        const bool suppressInitialProjection = inInitialTrackWindow
            && projectedUs <= kInitialPositionProjectionGraceCeilingUs
            && now - *lastSampleAt <= kInitialPositionProjectionGraceWindow;
        if (suppressInitialProjection) {
          if (player.lengthUs > 0) {
            return std::clamp<std::int64_t>(projectedUs, 0, player.lengthUs);
          }
          return projectedUs;
        }

        const auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(now - *lastSampleAt).count();
        if (elapsedUs > 0) {
          projectedUs += scaleDurationUs(elapsedUs, player.rate);
        }
      }
    }

    if (player.lengthUs > 0) {
      projectedUs = std::clamp<std::int64_t>(projectedUs, 0, player.lengthUs);
    } else {
      projectedUs = std::max<std::int64_t>(0, projectedUs);
    }
    return projectedUs;
  }

  std::optional<std::int64_t>
  evaluateSeeked(const MprisPlayerInfo& player, PlayerTracking& t, std::int64_t posUs, TimePoint now) {
    auto& offset = t.positionOffsetUs;
    std::int64_t offsetUs = offset.has_value() ? *offset : 0;
    std::int64_t normalizedUs = std::max<std::int64_t>(0, posUs - offsetUs);
    const std::int64_t previousPosUs = player.positionUs;
    auto& previousTrackRaw = t.previousTrackRawPositionUs;
    const bool looksLikePreviousTrackContinuation =
        previousTrackRaw.has_value() && std::llabs(posUs - *previousTrackRaw) <= kPreviousTrackContinuationSlackUs;

    if (looksLikePreviousTrackContinuation) {
      return std::nullopt;
    }

    if (offsetUs > 0) {
      offset = 0;
      offsetUs = 0;
      normalizedUs = std::max<std::int64_t>(0, posUs);
    }

    if (!isPlausibleTrackPosition(normalizedUs, player.lengthUs)) {
      return std::nullopt;
    }

    if (player.playbackStatus == "Paused" && normalizedUs > 0) {
      auto& pauseAt = t.recentNoSignalPauseAt;
      const bool recoveringRecentPause = pauseAt.has_value() && now - *pauseAt <= kNoSignalPauseRecoveryWindow;
      auto& lastSeekAt = t.lastSeekCommandAt;
      const bool recentLocalSeek = lastSeekAt.has_value() && now - *lastSeekAt <= kSeekPauseGraceWindow;
      const std::int64_t pausedJumpUs = std::llabs(normalizedUs - previousPosUs);
      if (recoveringRecentPause && !recentLocalSeek && pausedJumpUs >= kPauseRecoveryMinJumpUs) {
        pauseAt.reset();
      }
    }

    t.hasAuthoritativePositionSample = true;
    t.lastPositionSampleAt = now;
    t.previousTrackRawPositionUs = {};
    t.pendingPositionCandidateUs = {};
    t.pendingPositionCandidateMatches = {};
    t.pendingPositionCandidateAt = {};
    return normalizedUs;
  }

} // namespace mpris
