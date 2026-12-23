#include "pipewire/pipewire_state.h"

#include "pipewire/audio_route_selection.h"
#include "pipewire/pipewire_props.h"
#include "pipewire/privacy_capture_classification.h"
#include "system/v4l2_camera.h"

#include <algorithm>
#include <ranges>
#include <tuple>

namespace pipewire_state {

  namespace {

    bool hasProgramStreamIdentity(const PipeWireNodeData& nd) {
      if (isQemuStreamNode(nd)) {
        return true;
      }
      return !nd.applicationName.empty() || !nd.applicationId.empty() || !nd.applicationBinary.empty();
    }

    void groupApplicationVolumeSinks(const GraphView& g, AudioState& state) {
      // Links describe the actual route. Multiple channels to one node are fine, multiple destinations
      // are ambiguous. Only fall back to a requested target for streams without links (e.g. suspended).
      std::unordered_map<std::uint32_t, std::uint32_t> targets;
      for (const PipeWireLinkData& link : std::views::values(g.links)) {
        auto [it, inserted] = targets.emplace(link.outputNodeId, link.inputNodeId);
        if (!inserted && it->second != link.inputNodeId) {
          it->second = 0;
        }
      }
      for (const AudioNode& stream : state.programOutputs) {
        if (targets.contains(stream.id)) {
          continue;
        }
        if (g.metadataTargetObjects.contains(stream.id)) {
          targets.emplace(stream.id, stream.routeSinkId);
        } else if (const auto& node = *g.nodes.at(stream.id); !node.targetObject.empty()) {
          targets.emplace(stream.id, resolveTargetSink(g.nodes, node.targetObject, NumericTarget::ObjectSerial));
        } else if (!node.nodeTarget.empty()) {
          targets.emplace(stream.id, resolveTargetSink(g.nodes, node.nodeTarget, NumericTarget::NodeId));
        }
      }

      for (const AudioNode& sink : state.sinks) {
        if (sink.name.empty()
            || !std::ranges::contains(g.applicationVolumeSinks, sink.name)
            || !g.nodes.at(sink.id)->nodeVirtual
            || !sink.available
            || std::ranges::count(state.sinks, sink.name, &AudioNode::name) != 1) {
          continue;
        }

        // A shared sink would change other clients' volume. Require all inputs to be visible streams
        // from one known client, including every channel linked to the sink.
        std::vector<std::uint32_t> members;
        std::uint32_t clientId = 0;
        for (const AudioNode& stream : state.programOutputs) {
          const auto target = targets.find(stream.id);
          if (!isProgramStreamClass(stream.mediaClass) || target == targets.end() || target->second != sink.id) {
            continue;
          }
          const auto client = g.nodes.at(stream.id)->clientId;
          if (client == 0 || (clientId != 0 && clientId != client)) {
            members.clear();
            break;
          }
          clientId = client;
          members.push_back(stream.id);
        }
        if (members.empty() || std::ranges::any_of(std::views::values(g.links), [&](const PipeWireLinkData& link) {
              return link.inputNodeId == sink.id && !std::ranges::contains(members, link.outputNodeId);
            })) {
          continue;
        }

        std::erase_if(state.programOutputs, [&](const AudioNode& node) {
          return std::ranges::contains(members, node.id);
        });
        state.programOutputs.push_back(sink);
      }
    }

  } // namespace

  bool isProgramStreamClass(std::string_view mediaClass) { return mediaClass == "Stream/Output/Audio"; }

  bool isQemuStreamNode(const PipeWireNodeData& nd) {
    return isProgramStreamClass(nd.mediaClass) && nd.name.starts_with("qemu-system-");
  }

  bool isProgramOutputNode(const PipeWireNodeData& nd) {
    // Match the "Streams" pavucontrol shows: Stream/Output/Audio without node.link-group /
    // node.passive (loopback and filter endpoints). Streams that pin a sink via target.object
    // (Telegram/OpenAL, etc.) stay visible when they have client/app identity; anonymous
    // target.object nodes are still treated as filter plumbing.
    if (!isProgramStreamClass(nd.mediaClass) || !nd.streamClassificationReady) {
      return false;
    }
    if (!nd.linkGroup.empty() || nd.nodePassive) {
      return false;
    }
    if (!nd.requestedTarget().empty() && !hasProgramStreamIdentity(nd)) {
      return false;
    }
    return true;
  }

  std::uint32_t resolveTargetSink(const NodeMap& nodes, const std::string& target, NumericTarget numericTarget) {
    // Both properties accept names, but numeric node.target and target.object use different identifiers.
    const std::uint64_t number = pipewire_props::parseUint64Or(target);
    for (const auto& [id, nd] : nodes) {
      if (nd->mediaClass != "Audio/Sink") {
        continue;
      }
      const auto identifier = numericTarget == NumericTarget::NodeId ? id : nd->serial;
      if (number != 0 ? identifier == number : nd->name == target) {
        return id;
      }
    }
    return 0;
  }

  void buildState(const GraphView& g, AudioState& next, PrivacyState& nextPrivacy) {
    auto findNode = [&g](std::uint32_t nodeId) -> const PipeWireNodeData* {
      const auto it = g.nodes.find(nodeId);
      if (it == g.nodes.end() || it->second == nullptr) {
        return nullptr;
      }
      return it->second.get();
    };

    auto addCapture = [&nextPrivacy](PrivacyCaptureKind kind, std::uint32_t nodeId, std::string appName) {
      if (appName.empty()) {
        return false;
      }
      const auto duplicate = std::ranges::find_if(nextPrivacy.captures, [&](const PrivacyCapture& capture) {
        return capture.kind == kind && capture.appName == appName;
      });
      if (duplicate != nextPrivacy.captures.end()) {
        return false;
      }
      nextPrivacy.captures.push_back(
          PrivacyCapture{
              .kind = kind,
              .nodeId = nodeId,
              .appName = std::move(appName),
          }
      );
      return true;
    };

    auto addLinkedAudioCapture = [&addCapture](const PipeWireNodeData* node) {
      if (node == nullptr || !pollen::desktop::pipewire::isAudioCaptureConsumer(*node)) {
        return false;
      }
      return addCapture(PrivacyCaptureKind::Microphone, node->id, pollen::desktop::pipewire::privacyAppName(*node));
    };

    for (const auto& [id, nd] : g.nodes) {
      AudioNode node;
      node.id = id;
      node.serial = nd->serial;
      node.name = nd->name;
      node.description = nd->description;
      node.applicationName = nd->applicationName;
      node.applicationId = nd->applicationId;
      node.applicationBinary = nd->applicationBinary;
      node.streamTitle = nd->streamTitle;
      node.iconName = nd->iconName;
      node.mediaClass = nd->mediaClass;
      node.volume = nd->volume;
      node.balance = nd->balance;
      node.muted = nd->muted;
      node.channelCount = nd->channelCount;

      // Availability from the active output/input route: a device with a matching route that is
      // explicitly unavailable and no available alternative is hidden. Cards that report "unknown"
      // (many HDA/HiFi setups) stay visible.
      const std::uint32_t wantDir = pipewire_props::routeDirectionForMediaClass(nd->mediaClass);
      // SPA_DIRECTION_INPUT == 0, so `wantDir != 0` would wrongly exclude every Audio/Source; guard on the
      // media class being a device node instead (matches the isDeviceNode check used during route parsing).
      const bool isDeviceNode = nd->mediaClass == "Audio/Sink" || nd->mediaClass == "Audio/Source";
      const PipeWireDeviceData* device = nullptr;
      if (nd->deviceId != 0) {
        if (const auto devIt = g.devices.find(nd->deviceId); devIt != g.devices.end()) {
          device = &devIt->second;
        }
      }
      const AudioDeviceRoutes deviceRoutes =
          device != nullptr ? AudioDeviceRoutes{device->routes} : AudioDeviceRoutes{};
      node.available = !isDeviceNode || audioNodeRouteAvailable(nd->routes, deviceRoutes, wantDir, nd->profileDevice);

      if (nd->mediaClass == "Audio/Sink") {
        node.isDefault = (nd->name == g.defaultSinkName);
        if (node.isDefault) {
          next.defaultSinkId = id;
        }
        next.sinks.push_back(std::move(node));
      } else if (nd->mediaClass == "Audio/Source") {
        node.isDefault = (nd->name == g.defaultSourceName);
        if (node.isDefault) {
          next.defaultSourceId = id;
        }
        next.sources.push_back(std::move(node));
      } else if (isProgramOutputNode(*nd)) {
        next.programOutputs.push_back(std::move(node));
      }
    }

    // A stream whose target.object metadata is set does not follow the default sink. The value is
    // either an object.serial (what we write) or a node.name, per PipeWire's target.object contract;
    // "-1" is its "no target" sentinel.
    for (AudioNode& stream : next.programOutputs) {
      const auto targetIt = g.metadataTargetObjects.find(stream.id);
      if (targetIt == g.metadataTargetObjects.end() || targetIt->second == "-1") {
        continue;
      }
      stream.routePinned = true;
      stream.routeSinkId = resolveTargetSink(g.nodes, targetIt->second, NumericTarget::ObjectSerial);
    }

    if (!g.applicationVolumeSinks.empty()) {
      groupApplicationVolumeSinks(g, next);
    }

    for (const PipeWireLinkData& link : std::views::values(g.links)) {
      const PipeWireNodeData* source = findNode(link.outputNodeId);
      const PipeWireNodeData* consumer = findNode(link.inputNodeId);
      addLinkedAudioCapture(source);
      addLinkedAudioCapture(consumer);

      if (source == nullptr || consumer == nullptr) {
        continue;
      }

      const std::optional<PrivacyCaptureKind> kind =
          pollen::desktop::pipewire::classifyPrivacyCapture(*source, *consumer);
      if (!kind.has_value()) {
        continue;
      }

      addCapture(*kind, consumer->id, pollen::desktop::pipewire::privacyAppName(*consumer));
    }

    for (const auto& app : g.cameraApps) {
      // Keep PipeWire's richer application label when it already reports this camera client.
      const bool reported = std::ranges::any_of(nextPrivacy.captures, [&](const PrivacyCapture& capture) {
        if (capture.kind != PrivacyCaptureKind::Camera) {
          return false;
        }
        if (v4l2CameraSameApp(capture.appName, app)) {
          return true;
        }
        const auto* node = findNode(capture.nodeId);
        return node != nullptr
            && (v4l2CameraSameApp(node->applicationBinary, app) || v4l2CameraSameApp(node->applicationName, app));
      });
      if (!reported) {
        addCapture(PrivacyCaptureKind::Camera, 0, app);
      }
    }

    // Sort by id for stable ordering
    std::ranges::sort(next.sinks, {}, &AudioNode::id);
    std::ranges::sort(next.sources, {}, &AudioNode::id);
    std::ranges::sort(next.programOutputs, {}, &AudioNode::id);
    std::ranges::sort(nextPrivacy.captures, {}, [](const PrivacyCapture& capture) {
      return std::tie(capture.kind, capture.appName, capture.nodeId);
    });
  }

} // namespace pipewire_state
