#include "dbus/mpris/mpris_snapshot.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {

  constexpr auto kVolumeWriteGuard = std::chrono::milliseconds{400};
  constexpr auto kMetadataStabilizeWindow = std::chrono::milliseconds{900};
  constexpr double kPlaybackRateEpsilon = 0.0001;

} // namespace

namespace mpris {

  MprisPlayerInfo
  initialSnapshot(const MprisPlayerInfo& incoming, PlayerTracking& t, bool hadPositionSignal, TimePoint now) {
    MprisPlayerInfo initial = incoming;
    if (!hadPositionSignal) {
      initial.positionUs = 0;
    }
    t.trackSignature = logicalTrackSignature(initial);
    t.positionOffsetUs = 0;
    t.lastLogicalTrackChangeAt = now;
    t.lastPositionSampleAt = now;
    t.hasAuthoritativePositionSample = false;
    t.previousTrackRawPositionUs = {};
    t.pendingPositionCandidateUs = {};
    t.pendingPositionCandidateMatches = {};
    t.pendingPositionCandidateAt = {};
    return initial;
  }

  MergedSnapshot mergeSnapshot(
      const MprisPlayerInfo& previous_info, const MprisPlayerInfo& info, PlayerTracking& t, bool hadPositionSignal,
      TimePoint now
  ) {

    MprisPlayerInfo merged = info;
    // Keep the previous art only while the same logical track refreshes its metadata.
    const bool sameLogicalTrack = logicalTrackSignature(info) == logicalTrackSignature(previous_info);
    if (sameLogicalTrack && merged.artUrl.empty() && !previous_info.artUrl.empty()) {
      merged.artUrl = previous_info.artUrl;
    }

    const bool incomingSnapshotEmpty = merged.playbackStatus.empty()
        && merged.trackId.empty()
        && merged.title.empty()
        && merged.artists.empty()
        && merged.album.empty()
        && merged.sourceUrl.empty()
        && merged.artUrl.empty()
        && merged.lengthUs == 0;
    if (incomingSnapshotEmpty) {
      merged = previous_info;
    }

    const bool previousStrong = hasStrongNowPlayingMetadata(previous_info) || !previous_info.artUrl.empty();
    const bool incomingWeak = !hasStrongNowPlayingMetadata(info);
    auto& lastStrongAt = t.lastStrongMetadataUpdate;
    const bool withinStabilizeWindow = lastStrongAt.has_value() && now - *lastStrongAt < kMetadataStabilizeWindow;
    auto& lastSeekAt = t.lastSeekCommandAt;
    const bool recentLocalSeek = lastSeekAt.has_value() && now - *lastSeekAt <= kSeekPauseGraceWindow;

    if (merged.playbackStatus == "Playing"
        && previousStrong
        && incomingWeak
        && withinStabilizeWindow
        && recentLocalSeek) {
      const std::string incomingArtUrl = info.artUrl;
      const std::string incomingSourceUrl = info.sourceUrl;
      merged.trackId = previous_info.trackId;
      merged.title = previous_info.title;
      merged.artists = previous_info.artists;
      merged.album = previous_info.album;
      merged.sourceUrl = previous_info.sourceUrl;
      merged.artUrl = previous_info.artUrl;
      if (!incomingArtUrl.empty()) {
        merged.artUrl = incomingArtUrl;
      }
      if (!incomingSourceUrl.empty()) {
        merged.sourceUrl = incomingSourceUrl;
      }
    }

    const std::string newSignature = logicalTrackSignature(merged);
    auto& storedSignature = t.trackSignature;
    const std::string previousSignature =
        storedSignature.has_value() ? *storedSignature : logicalTrackSignature(previous_info);

    auto& offset = t.positionOffsetUs;
    if (!offset.has_value()) {
      offset = 0;
    }

    const bool previousPositionAuthoritative = t.hasAuthoritativePositionSample;

    const bool logicalTrackChanged = !newSignature.empty() && previousSignature != newSignature;
    const bool playbackStatusChanged = previous_info.playbackStatus != merged.playbackStatus;

    if (!logicalTrackChanged
        && merged.lengthUs == 0
        && previous_info.lengthUs > 0
        && merged.playbackStatus != "Stopped") {
      merged.lengthUs = previous_info.lengthUs;
    }

    if (previousPositionAuthoritative
        && !logicalTrackChanged
        && !hadPositionSignal
        && previous_info.playbackStatus == "Playing"
        && merged.playbackStatus == "Paused"
        && previous_info.canSeek) {
      t.recentNoSignalPauseAt = now;
    } else if (merged.playbackStatus != "Paused") {
      t.recentNoSignalPauseAt = {};
    }

    bool preservedNormalizedPosition = false;
    if (previousPositionAuthoritative
        && !logicalTrackChanged
        && !hadPositionSignal
        && previous_info.playbackStatus != "Stopped"
        && merged.playbackStatus != "Stopped"
        && previous_info.positionUs != merged.positionUs) {
      bool preservePreviousPosition = playbackStatusChanged;
      if (!preservePreviousPosition) {
        auto& lastSampleAt = t.lastPositionSampleAt;
        const std::int64_t elapsedSinceSampleUs = lastSampleAt.has_value()
            ? std::chrono::duration_cast<std::chrono::microseconds>(now - *lastSampleAt).count()
            : 0;
        const double expandedRate = std::max(1.0, std::abs(previous_info.rate));
        const auto scaledElapsedUs = scaleDurationUs(elapsedSinceSampleUs, expandedRate);
        const std::int64_t rawDeltaUs = std::llabs(merged.positionUs - previous_info.positionUs);
        const std::int64_t maxReasonableDeltaUs = std::max<std::int64_t>(5'000'000, scaledElapsedUs + 2'000'000);
        preservePreviousPosition = rawDeltaUs > maxReasonableDeltaUs;
        if (!preservePreviousPosition
            && previous_info.playbackStatus == "Paused"
            && merged.playbackStatus == "Paused") {
          preservePreviousPosition = !recentLocalSeek && rawDeltaUs < kPausedSameTrackPositionJumpToleranceUs;
        }
      }

      if (preservePreviousPosition) {
        merged.positionUs = previous_info.positionUs;
        preservedNormalizedPosition = true;
      }
    }
    if (previousPositionAuthoritative
        && !logicalTrackChanged
        && !hadPositionSignal
        && merged.positionUs == 0
        && previous_info.positionUs > 0
        && previous_info.playbackStatus != "Stopped"
        && merged.playbackStatus != "Stopped") {
      merged.positionUs = previous_info.positionUs;
      preservedNormalizedPosition = true;
    }
    const bool rateChanged = std::abs(previous_info.rate - merged.rate) > kPlaybackRateEpsilon;
    if (rateChanged
        && previousPositionAuthoritative
        && previous_info.playbackStatus == "Playing"
        && merged.playbackStatus == "Playing"
        && !logicalTrackChanged) {
      merged.positionUs = projectPositionUs(previous_info, t, now);
      preservedNormalizedPosition = true;
    }
    if (logicalTrackChanged) {
      const std::int64_t previousOffset = *offset;
      const std::int64_t previousNormalized = std::max<std::int64_t>(0, previous_info.positionUs - previousOffset);
      const std::int64_t previousRawPositionUs = std::max<std::int64_t>(0, previous_info.positionUs + previousOffset);
      t.previousTrackRawPositionUs = previousRawPositionUs;
      offset = 0;
      const bool looksLikePreviousTrackContinuation = merged.positionUs > 5'000'000
          && previousNormalized > 5'000'000
          && std::llabs(merged.positionUs - previousRawPositionUs) <= kPreviousTrackContinuationSlackUs;
      if (looksLikePreviousTrackContinuation) {
        offset = merged.positionUs;
      }

      t.lastLogicalTrackChangeAt = now;
      t.hasAuthoritativePositionSample = false;
      t.recentNoSignalPauseAt = {};
      t.lastPositionSampleAt = now;
      t.pendingPositionCandidateUs = {};
      t.pendingPositionCandidateMatches = {};
      t.pendingPositionCandidateAt = {};
    }

    if (!preservedNormalizedPosition) {
      const std::int64_t offsetUs = *offset;
      merged.positionUs = std::max<std::int64_t>(0, merged.positionUs - offsetUs);
    }
    t.trackSignature = newSignature;
    if (hadPositionSignal) {
      t.hasAuthoritativePositionSample = true;
    }
    if (previous_info.positionUs != merged.positionUs
        || previous_info.playbackStatus != merged.playbackStatus
        || rateChanged) {
      t.lastPositionSampleAt = now;
    }

    // The debounced PropertiesChanged often reports the previous step. Keep the volume we just sent
    // until the player echoes that value.
    {
      const auto& adjust = t.relativeAdjust;
      const bool recent = now - adjust.lastAt <= kVolumeWriteGuard;
      if (recent && std::abs(merged.volume - static_cast<double>(adjust.target)) > kVolumeWriteGuardEpsilon) {
        merged.volume = adjust.target;
      }
    }

    return {.info = std::move(merged), .rateChanged = rateChanged};
  }

} // namespace mpris
