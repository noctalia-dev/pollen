#pragma once

#include "pipewire/audio_route_selection.h"
#include "pipewire/pipewire_graph.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct spa_dict;
struct spa_pod;

// Stateless decoding of PipeWire property dictionaries and SPA pods into the tracked graph objects.
namespace pipewire_props {

  // Empty when the key is absent.
  std::string dictGet(const spa_dict* dict, const char* key);

  bool applyStreamFilterPropsFromDict(PipeWireNodeData& nd, const spa_dict* props, bool mergeOnly);

  std::uint32_t parseUint32Or(const std::string& value, std::uint32_t fallback = 0);

  std::uint64_t parseUint64Or(const std::string& value, std::uint64_t fallback = 0);

  std::int32_t parseInt32Or(const std::string& value, std::int32_t fallback = kAnyProfileDevice);

  std::optional<float> parseFloat(const std::string& value);

  std::optional<bool> parseBool(const std::string& value);

  bool applyClientPropsFromDict(PipeWireClientData& client, const spa_dict* props);

  struct ParsedPropsVolumes {
    float channelVol = 1.0F;
    float scalarVol = 1.0F;
    float softVol = 1.0F;
    std::uint32_t channelCount = 0;
    bool hasChannel = false;
    bool hasScalar = false;
    bool hasSoft = false;
  };

  // Reads the volume fields of a SPA_PARAM_Props object over `basis`.
  void parsePropsObjectVolumeFields(const spa_pod* propsPod, ParsedPropsVolumes basis, ParsedPropsVolumes* out);

  float resolvedVolume(const ParsedPropsVolumes& p);

  // Volume write guard: a read-back within the guard window that differs from the value we just
  // wrote is a stale echo.
  bool shouldRejectVolumeWrite(const PipeWireNodeData& nd, float candidateVol);

  void confirmVolumeWrite(PipeWireNodeData& nd, float candidateVol);

  bool mergeIncomingVolumes(PipeWireNodeData& nd, const ParsedPropsVolumes& p);

  // Device ParamRoute updates are per-direction; applying every route's volume to all nodes on the same
  // device.id merges playback and capture on combo hardware (see activeRouteForDirection).
  bool routeVolumeDirectionMatchesNode(std::string_view mediaClass, std::uint32_t routeDirection);

  void upsertRoute(std::vector<PipeWireDeviceRoute>& routes, PipeWireDeviceRoute route);

  std::uint32_t routeDirectionForMediaClass(std::string_view mediaClass);

} // namespace pipewire_props
