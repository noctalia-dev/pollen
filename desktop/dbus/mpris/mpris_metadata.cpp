#include "dbus/mpris/mpris_metadata.h"

#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <sdbus-c++/Types.h>

std::string joinedArtists(const std::vector<std::string>& artists) {
  if (artists.empty()) {
    return {};
  }
  std::string joined = artists.front();
  for (std::size_t i = 1; i < artists.size(); ++i) {
    joined += ", ";
    joined += artists[i];
  }
  return joined;
}

namespace {

  std::string get_string_from_variant(const std::map<std::string, sdbus::Variant>& values, std::string_view key) {
    const auto it = values.find(std::string{key});
    if (it == values.end()) {
      return {};
    }

    try {
      return it->second.get<std::string>();
    } catch (const sdbus::Error&) {
      return {};
    }
  }

  std::string get_object_path_from_variant(const std::map<std::string, sdbus::Variant>& values, std::string_view key) {
    const auto it = values.find(std::string{key});
    if (it == values.end()) {
      return {};
    }

    try {
      return it->second.get<sdbus::ObjectPath>();
    } catch (const sdbus::Error&) {
      try {
        return it->second.get<std::string>();
      } catch (const sdbus::Error&) {
        return {};
      }
    }
  }

  std::vector<std::string>
  get_string_array_from_variant(const std::map<std::string, sdbus::Variant>& values, std::string_view key) {
    const auto it = values.find(std::string{key});
    if (it == values.end()) {
      return {};
    }

    try {
      return it->second.get<std::vector<std::string>>();
    } catch (const sdbus::Error&) {
      return {};
    }
  }

  int64_t get_int64_from_variant(const std::map<std::string, sdbus::Variant>& values, std::string_view key) {
    const auto it = values.find(std::string{key});
    if (it == values.end()) {
      return 0;
    }

    try {
      return it->second.get<int64_t>();
    } catch (const sdbus::Error&) {
      try {
        const auto value = it->second.get<uint64_t>();
        return value > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) ? std::numeric_limits<int64_t>::max()
                                                                                  : static_cast<int64_t>(value);
      } catch (const sdbus::Error&) {
        try {
          return static_cast<int64_t>(it->second.get<int32_t>());
        } catch (const sdbus::Error&) {
          try {
            return static_cast<int64_t>(it->second.get<uint32_t>());
          } catch (const sdbus::Error&) {
            return 0;
          }
        }
      }
    }
  }

  std::string get_string_from_props(const std::map<std::string, sdbus::Variant>& props, const char* key) {
    auto it = props.find(key);
    if (it == props.end()) {
      return {};
    }
    try {
      return it->second.get<std::string>();
    } catch (const sdbus::Error&) {
      return {};
    }
  }

  std::string
  get_string_from_props_or(const std::map<std::string, sdbus::Variant>& props, const char* key, const char* fallback) {
    auto it = props.find(key);
    if (it == props.end()) {
      return fallback;
    }
    try {
      return it->second.get<std::string>();
    } catch (const sdbus::Error&) {
      return fallback;
    }
  }

  bool get_bool_from_props(const std::map<std::string, sdbus::Variant>& props, const char* key) {
    auto it = props.find(key);
    if (it == props.end()) {
      return false;
    }
    try {
      return it->second.get<bool>();
    } catch (const sdbus::Error&) {
      return false;
    }
  }

  double get_double_from_props(const std::map<std::string, sdbus::Variant>& props, const char* key, double fallback) {
    auto it = props.find(key);
    if (it == props.end()) {
      return fallback;
    }
    try {
      return it->second.get<double>();
    } catch (const sdbus::Error&) {
      return fallback;
    }
  }

  std::map<std::string, sdbus::Variant>
  get_variant_map_from_props(const std::map<std::string, sdbus::Variant>& props, const char* key) {
    auto it = props.find(key);
    if (it == props.end()) {
      return {};
    }
    try {
      return it->second.get<std::map<std::string, sdbus::Variant>>();
    } catch (const sdbus::Error&) {
      return {};
    }
  }

  std::vector<std::string> normalizeArtists(std::vector<std::string> artists) {
    std::erase_if(artists, [](const std::string& artist) { return StringUtils::trim(artist).empty(); });
    return artists;
  }

  std::string normalizeTrackId(std::string trackId) {
    if (trackId.ends_with("/NoTrack")) {
      return {};
    }
    return trackId;
  }

  std::string canonicalTrackSourceUrl(std::string_view rawUrl) {
    if (rawUrl.empty()) {
      return {};
    }

    std::string url(rawUrl);
    const auto fragmentPos = url.find('#');
    if (fragmentPos != std::string::npos) {
      url.resize(fragmentPos);
    }

    const auto queryPos = url.find('?');
    if (queryPos == std::string::npos) {
      return url;
    }

    std::string base = url.substr(0, queryPos);
    const std::string query = url.substr(queryPos + 1);
    std::vector<std::string> keptParams;
    std::size_t start = 0;
    while (start <= query.size()) {
      const auto end = query.find('&', start);
      const std::string_view param = end == std::string::npos ? std::string_view(query).substr(start)
                                                              : std::string_view(query).substr(start, end - start);
      if (!param.empty()) {
        const auto equalsPos = param.find('=');
        const std::string_view key = equalsPos == std::string::npos ? param : param.substr(0, equalsPos);
        if (key != "t" && key != "start" && key != "time_continue") {
          keptParams.emplace_back(param);
        }
      }
      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }

    if (keptParams.empty()) {
      return base;
    }

    std::string normalized = base + "?";
    for (std::size_t i = 0; i < keptParams.size(); ++i) {
      if (i > 0) {
        normalized += '&';
      }
      normalized += keptParams[i];
    }
    return normalized;
  }

  constexpr double kMinPlaybackRate = -64.0;
  constexpr double kMaxPlaybackRate = 64.0;

  double sanitizeRate(double rawRate) {
    if (!std::isfinite(rawRate)) {
      return 1.0;
    }
    return std::clamp(rawRate, kMinPlaybackRate, kMaxPlaybackRate);
  }

  // Some players report "infinite" stream duration as a sentinel near int64 max.
  // Treat those as unknown length (0) so UI duration/progress stays sane.
  int64_t sanitizeLengthUs(int64_t rawLengthUs) {
    if (rawLengthUs <= 0) {
      return 0;
    }
    constexpr int64_t kInfiniteLengthUsFloor = std::numeric_limits<int64_t>::max() / 1024;
    if (rawLengthUs >= kInfiniteLengthUsFloor) {
      return 0;
    }
    return rawLengthUs;
  }

} // namespace

std::string logicalTrackSignature(const MprisPlayerInfo& info) {
  const std::string canonicalSourceUrl = canonicalTrackSourceUrl(info.sourceUrl);
  if (!canonicalSourceUrl.empty()) {
    return std::format("{}\n{}", info.trackId, canonicalSourceUrl);
  }
  return std::format("{}\n{}\n{}\n{}", info.trackId, info.title, joinedArtists(info.artists), info.album);
}

namespace mpris {

  MprisPlayerInfo readPlayerInfo(
      const std::string& busName, const std::map<std::string, sdbus::Variant>& rootProps,
      const std::map<std::string, sdbus::Variant>& playerProps
  ) {
    auto metadata = get_variant_map_from_props(playerProps, "Metadata");
    std::string trackId = normalizeTrackId(get_object_path_from_variant(metadata, "mpris:trackid"));
    std::vector<std::string> artists = normalizeArtists(get_string_array_from_variant(metadata, "xesam:artist"));

    return MprisPlayerInfo{
        .busName = busName,
        .identity = get_string_from_props(rootProps, "Identity"),
        .desktopEntry = get_string_from_props(rootProps, "DesktopEntry"),
        .playbackStatus = get_string_from_props(playerProps, "PlaybackStatus"),
        .trackId = std::move(trackId),
        .title = get_string_from_variant(metadata, "xesam:title"),
        .artists = std::move(artists),
        .album = get_string_from_variant(metadata, "xesam:album"),
        .sourceUrl = get_string_from_variant(metadata, "xesam:url"),
        .artUrl = get_string_from_variant(metadata, "mpris:artUrl"),
        .loopStatus = get_string_from_props_or(playerProps, "LoopStatus", "None"),
        .shuffle = get_bool_from_props(playerProps, "Shuffle"),
        .volume = get_double_from_props(playerProps, "Volume", 1.0),
        .rate = sanitizeRate(get_double_from_props(playerProps, "Rate", 1.0)),
        .positionUs = 0,
        .lengthUs = sanitizeLengthUs(get_int64_from_variant(metadata, "mpris:length")),
        .canControl = get_bool_from_props(playerProps, "CanControl"),
        .canPlay = get_bool_from_props(playerProps, "CanPlay"),
        .canPause = get_bool_from_props(playerProps, "CanPause"),
        .canGoNext = get_bool_from_props(playerProps, "CanGoNext"),
        .canGoPrevious = get_bool_from_props(playerProps, "CanGoPrevious"),
        .canSeek = get_bool_from_props(playerProps, "CanSeek"),
    };
  }

  bool isValidLoopStatus(std::string_view loopStatus) {
    return loopStatus == "None" || loopStatus == "Track" || loopStatus == "Playlist";
  }

  bool hasStrongNowPlayingMetadata(const MprisPlayerInfo& info) {
    // Track IDs/source URLs can exist during transient "loading" states where the
    // user-visible metadata is still placeholder-only (e.g. app identity + logo).
    // Treat metadata as strong only when actual now-playing fields are present.
    return !info.title.empty() || !info.artists.empty() || !info.album.empty();
  }
} // namespace mpris
