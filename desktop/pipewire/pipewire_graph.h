#pragma once

#include "pipewire/audio_card.h"
#include "pipewire/mixer_levels.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <spa/param/param.h>
#include <string>
#include <unordered_map>
#include <vector>

class PipeWireGraph;
struct pw_client;
struct pw_client_info;
struct pw_core;
struct pw_device_info;
struct pw_metadata;
struct pw_metadata_events;
struct pw_node_info;
struct pw_registry;
struct spa_dict;
struct spa_pod;
struct pw_device;
struct pw_node;
struct spa_hook;

// PipeWire registry objects PipeWireGraph tracks. The `graph` back-pointers serve the C listener
// callbacks.

struct PipeWireDeviceRoute {
  std::int32_t index = -1;
  std::int32_t device = -1;
  std::uint32_t direction = 0;
  std::int32_t priority = 0;
  std::uint32_t available = SPA_PARAM_AVAILABILITY_unknown;
  bool muted = false;
};
struct PipeWireNodeData {
  PipeWireGraph* graph = nullptr;
  std::uint32_t id = 0;
  std::uint64_t serial = 0;
  std::uint32_t clientId = 0;
  std::string name;
  std::string description;
  std::string applicationName;
  std::string applicationId;
  std::string applicationBinary;
  std::string streamTitle;
  std::string mediaName;
  std::string iconName;
  std::string mediaClass;
  std::string linkGroup;
  std::string targetObject;
  std::string nodeTarget;
  bool nodePassive = false;
  bool nodeVirtual = false;
  bool streamCaptureSink = false;
  bool running = false;
  bool streamClassificationReady = false;
  bool hasReadablePropsParam = false;
  bool hasReadableRouteParam = false;
  float volume = 1.0F;
  std::optional<float> balance;
  std::optional<MixerLevels> mixerLevels;
  // Software / node-route mute from PipeWire props (SPA_PARAM_Props, node routes). For device nodes
  // swMute mirrors the authoritative mixer-api mute.
  bool swMute = false;
  bool nodeRouteMute = false;
  // Monitor-port mute (SPA_PROP_monitorMute). Route-less virtual sources such as EasyEffects'
  // null-audio-sink capture from monitor ports, which ignore SPA_PROP_mute unless the node sets
  // monitor.channel-volumes.
  bool monitorMute = false;
  // Effective mute for UI (includes device-route mute).
  bool muted = false;
  std::uint32_t channelCount = 0;
  std::uint32_t deviceId = 0;
  // Binds this node to the matching route.device from its card's ParamRoute table.
  std::int32_t profileDevice = -1;
  bool hasRoute = false;
  std::int32_t routeIndex = -1;
  std::int32_t routeDevice = -1;
  std::uint32_t routeDirection = 0;
  std::vector<PipeWireDeviceRoute> routes;
  float lastWrittenVolume = -1.0F;
  std::chrono::steady_clock::time_point volumeWriteGuardUntil;
  struct pw_node* proxy = nullptr;
  spa_hook* listener = nullptr;

  const std::string& requestedTarget() const { return targetObject.empty() ? nodeTarget : targetObject; }
};
struct PipeWireClientData {
  PipeWireGraph* graph = nullptr;
  std::uint32_t id = 0;
  std::string name;
  std::string appId;
  std::string binary;
  std::string iconName;
  struct pw_client* proxy = nullptr;
  spa_hook* listener = nullptr;
};
struct PipeWireDeviceData {
  PipeWireGraph* graph = nullptr;
  std::uint32_t id = 0;
  AudioCard card;
  int cardSync = -1;
  struct pw_device* proxy = nullptr;
  spa_hook* listener = nullptr;
  std::vector<PipeWireDeviceRoute> routes;
};
struct PipeWireLinkData {
  std::uint32_t id = 0;
  std::uint32_t outputNodeId = 0;
  std::uint32_t inputNodeId = 0;
};

// The PipeWire registry as the desktop sees it: clients, devices, audio/video nodes, links and the
// "default" metadata, kept current from registry, info, param and metadata events. Calls `changed`
// whenever the derived audio or privacy state may differ.
// Deprecated per-stream routing key in the "default" metadata; PipeWire ships no PW_KEY_* for it.
inline constexpr auto kMetadataTargetNodeKey = "target.node";

class PipeWireGraph {
public:
  using NodeMap = std::unordered_map<std::uint32_t, std::unique_ptr<PipeWireNodeData>>;

  explicit PipeWireGraph(std::function<void()> changed);
  ~PipeWireGraph();

  PipeWireGraph(const PipeWireGraph&) = delete;
  PipeWireGraph& operator=(const PipeWireGraph&) = delete;

  // Binds the registry of `core`; false when it is unavailable.
  [[nodiscard]] bool attach(pw_core* core);
  // Destroys every proxy and listener and forgets the graph.
  void detach();

  // Device nodes re-read their Props and Route params after the default changes.
  [[nodiscard]] bool takePendingDeviceParamsEnum();
  void enumDefaultAudioDeviceParams();

  // Returns whether the list changed.
  bool setApplicationVolumeSinks(const std::vector<std::string>& names);
  // Optimistic default while WirePlumber applies it.
  void setDefaultNodeName(bool sink, std::string name);
  void recomputeEffectiveMute(PipeWireNodeData& nd);
  void onMixerVolumeChanged(std::uint32_t id, const MixerLevels& levels);
  // Records a program-stream write so stale SPA_PARAM_Props echoes can be rejected until the daemon
  // confirms it. Device nodes are authoritative through mixer-api and skip this.
  static void noteVolumeWritten(PipeWireNodeData& nd, float volume);

  [[nodiscard]] NodeMap& nodes() noexcept { return m_nodes; }
  [[nodiscard]] const NodeMap& nodes() const noexcept { return m_nodes; }
  [[nodiscard]] const std::unordered_map<std::uint32_t, PipeWireDeviceData>& devices() const noexcept {
    return m_devices;
  }
  [[nodiscard]] const std::unordered_map<std::uint32_t, PipeWireLinkData>& links() const noexcept { return m_links; }
  [[nodiscard]] const std::unordered_map<std::uint32_t, std::string>& metadataTargetObjects() const noexcept {
    return m_metadataTargetObjects;
  }
  [[nodiscard]] const std::string& defaultSinkName() const noexcept { return m_defaultSinkName; }
  [[nodiscard]] const std::string& defaultSourceName() const noexcept { return m_defaultSourceName; }
  [[nodiscard]] const std::vector<std::string>& applicationVolumeSinks() const noexcept {
    return m_applicationVolumeSinks;
  }
  [[nodiscard]] pw_metadata* defaultMetadata() const noexcept { return m_defaultMetadata; }
  // Perceptual volume WirePlumber gives every media.role=Notification stream, shown as "System Sounds" by
  // pavucontrol. Empty while WirePlumber does not publish it.
  [[nodiscard]] std::optional<float> systemSoundsVolume() const noexcept { return m_systemSoundsVolume; }
  bool setSystemSoundsVolume(float volume);

  // Called from the C listener callbacks.
  void onRegistryGlobal(std::uint32_t id, const char* type, std::uint32_t version, const spa_dict* props);
  void onRegistryGlobalRemove(std::uint32_t id);
  void onClientInfo(std::uint32_t id, const pw_client_info* info);
  void finishCardQueries(int sequence);
  void onDeviceInfo(std::uint32_t id, const pw_device_info* info);
  void onDeviceParam(std::uint32_t id, int sequence, std::uint32_t paramId, std::uint32_t index, const spa_pod* param);
  void onNodeInfo(std::uint32_t id, const pw_node_info* info);
  void
  onNodeParam(std::uint32_t id, std::uint32_t paramId, std::uint32_t index, std::uint32_t next, const spa_pod* param);
  void parseDefaultNodes(const spa_dict* props);
  void onTargetObjectMetadata(std::uint32_t subject, const std::string& target);
  void onSystemSoundsMetadata(const char* value);

private:
  void bindMetadata(std::uint32_t id, const char* type, const pw_metadata_events& events, pw_metadata*& slot);
  void refreshNodeIdentity(PipeWireNodeData& nd);
  void applyVolumePropsFromDict(PipeWireNodeData& nd, const spa_dict* props, bool applyMixerFieldsFromDict = true);

  std::function<void()> m_changed;
  pw_core* m_core = nullptr;
  pw_registry* m_registry = nullptr;
  spa_hook* m_registryListener = nullptr;
  pw_metadata* m_defaultMetadata = nullptr;
  pw_metadata* m_routeSettings = nullptr;
  std::uint32_t m_routeSettingsId = 0;
  std::optional<float> m_systemSoundsVolume;
  bool m_pendingDefaultAudioDevicePropsEnum = false;
  std::unordered_map<std::uint32_t, std::unique_ptr<PipeWireNodeData>> m_nodes;
  std::unordered_map<std::uint32_t, PipeWireClientData> m_clients;
  std::unordered_map<std::uint32_t, PipeWireDeviceData> m_devices;
  std::unordered_map<std::uint32_t, PipeWireLinkData> m_links;
  std::vector<std::string> m_applicationVolumeSinks;
  // Explicit stream routes from the "default" metadata, keyed by subject node id. Held here rather
  // than on PipeWireNodeData: the metadata is authoritative and independent of node registration order,
  // while targetObject and nodeTarget are the node's own creation-time properties.
  std::unordered_map<std::uint32_t, std::string> m_metadataTargetObjects;
  std::vector<std::function<void()>> m_metadataCleanups;
  std::string m_defaultSinkName;
  std::string m_defaultSourceName;
};
