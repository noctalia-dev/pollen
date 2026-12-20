#pragma once

#include <chrono>
#include <cstdint>
#include <spa/param/param.h>
#include <string>
#include <vector>

class PipeWireService;
struct pw_client;
struct pw_device;
struct pw_node;
struct spa_hook;

// PipeWire registry objects PipeWireService tracks. The `service` back-pointers serve the C listener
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
  PipeWireService* service = nullptr;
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
  bool streamClassificationReady = false;
  bool hasReadablePropsParam = false;
  bool hasReadableRouteParam = false;
  float volume = 1.0F;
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
  PipeWireService* service = nullptr;
  std::uint32_t id = 0;
  std::string name;
  std::string appId;
  std::string binary;
  std::string iconName;
  struct pw_client* proxy = nullptr;
  spa_hook* listener = nullptr;
};
struct PipeWireDeviceData {
  PipeWireService* service = nullptr;
  std::uint32_t id = 0;
  struct pw_device* proxy = nullptr;
  spa_hook* listener = nullptr;
  std::vector<PipeWireDeviceRoute> routes;
};
struct PipeWireLinkData {
  std::uint32_t id = 0;
  std::uint32_t outputNodeId = 0;
  std::uint32_t inputNodeId = 0;
};
