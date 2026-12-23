#pragma once

#include "icons/desktop_entry.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct AudioNode;
struct MprisPlayerInfo;

// Works out which application a playback stream belongs to, from its PipeWire properties, the installed
// applications and the media players on the bus.
namespace program_identity {

  struct ProgramIdentity {
    std::string displayName;
    std::optional<DesktopEntry> desktop;
  };

  ProgramIdentity resolve(const AudioNode& node, const MprisPlayerInfo* player);

  // What the stream is playing, or empty when nothing says more than the application name.
  std::string mediaTitle(const AudioNode& node, const MprisPlayerInfo* player, std::string_view displayName);

  std::vector<std::string> iconNames(const AudioNode& node, std::string_view displayName);

  // The player that shares an identifier with the stream, preferring one that is playing.
  const MprisPlayerInfo* findMatchingPlayer(const std::vector<MprisPlayerInfo>& players, const AudioNode& node);

  // Debug logs, written only when the result differs from the one recorded in `lastKey`.
  void
  logDesktopEntryMatchIfChanged(std::string& lastKey, std::uint32_t nodeId, const std::optional<DesktopEntry>& entry);
  void logResolutionIfChanged(
      std::string& lastKey, const AudioNode& node, const MprisPlayerInfo* player, std::string_view resolvedAppName,
      std::size_t mprisPlayerCount
  );

} // namespace program_identity
