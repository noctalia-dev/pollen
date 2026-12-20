#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace sdbus {
  class Variant;
} // namespace sdbus

struct MprisPlayerInfo {
  std::string busName;
  std::string identity;
  std::string desktopEntry;
  std::string playbackStatus;
  std::string trackId;
  std::string title;
  std::vector<std::string> artists;
  std::string album;
  std::string sourceUrl;
  std::string artUrl;
  std::string loopStatus{"None"};
  bool shuffle{false};
  double volume{1.0};
  double rate{1.0};
  int64_t positionUs{0};
  int64_t lengthUs{0};
  bool canControl{false};
  bool canPlay{false};
  bool canPause{false};
  bool canGoNext{false};
  bool canGoPrevious{false};
  bool canSeek{false};

  bool operator==(const MprisPlayerInfo&) const = default;
};

// Joins artist names with ", ".
std::string joinedArtists(const std::vector<std::string>& artists);

// Identity of the track a player is on, independent of the display strings that churn while a
// player seeks or buffers. Prefers the track id plus a source URL normalized against playback
// position parameters, and falls back to the metadata strings when there is no source URL.
std::string logicalTrackSignature(const MprisPlayerInfo& info);

namespace mpris {

  // Builds a player snapshot from the org.mpris.MediaPlayer2 root and Player property maps,
  // normalizing artists and the track id and sanitizing rate and length. positionUs is left at 0.
  [[nodiscard]] MprisPlayerInfo readPlayerInfo(
      const std::string& busName, const std::map<std::string, sdbus::Variant>& rootProps,
      const std::map<std::string, sdbus::Variant>& playerProps
  );

  [[nodiscard]] bool isValidLoopStatus(std::string_view loopStatus);

  // Whether the snapshot carries enough metadata to name what is playing.
  [[nodiscard]] bool hasStrongNowPlayingMetadata(const MprisPlayerInfo& info);

} // namespace mpris
