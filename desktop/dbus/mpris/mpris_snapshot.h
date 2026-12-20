#pragma once

#include "dbus/mpris/mpris_position.h"

namespace mpris {

  // Volume written by us is kept over echoes within this distance of the write.
  inline constexpr double kVolumeWriteGuardEpsilon = 0.02;

  struct MergedSnapshot {
    MprisPlayerInfo info;
    bool rateChanged = false;
  };

  // First snapshot of a newly seen player: resets `tracking` to a fresh track.
  [[nodiscard]] MprisPlayerInfo
  initialSnapshot(const MprisPlayerInfo& incoming, PlayerTracking& tracking, bool hadPositionSignal, TimePoint now);

  // Merges a property refresh into the previous snapshot: keeps metadata stable across seek bursts,
  // keeps the length and position continuous when the player reports stale values, rebases the
  // position offset on a logical track change, and holds a volume we just wrote until it echoes.
  [[nodiscard]] MergedSnapshot mergeSnapshot(
      const MprisPlayerInfo& previous_info, const MprisPlayerInfo& info, PlayerTracking& tracking,
      bool hadPositionSignal, TimePoint now
  );

} // namespace mpris
