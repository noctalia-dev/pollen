#pragma once

#include "pipewire/pipewire_graph.h"
#include "pipewire/pipewire_service.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Derives the published AudioState and PrivacyState from the tracked PipeWire graph.
namespace pipewire_state {

  using NodeMap = std::unordered_map<std::uint32_t, std::unique_ptr<PipeWireNodeData>>;

  struct GraphView {
    const NodeMap& nodes;
    const std::unordered_map<std::uint32_t, PipeWireDeviceData>& devices;
    const std::unordered_map<std::uint32_t, PipeWireLinkData>& links;
    // target.object metadata per stream node id.
    const std::unordered_map<std::uint32_t, std::string>& metadataTargetObjects;
    const std::string& defaultSinkName;
    const std::string& defaultSourceName;
    // Virtual sinks shown as one application row when a single client feeds them.
    const std::vector<std::string>& applicationVolumeSinks;
    // Direct V4L2 camera users.
    const std::vector<std::string>& cameraApps;
  };

  // Sorted sinks, sources and program outputs, plus deduplicated privacy captures.
  void buildState(const GraphView& graph, AudioState& audio, PrivacyState& privacy);

  // Numeric node.target values are node ids; numeric target.object values are object serials.
  enum class NumericTarget : std::uint8_t { ObjectSerial, NodeId };
  // Sink node id for a stream target (name or number); 0 when none matches.
  [[nodiscard]] std::uint32_t
  resolveTargetSink(const NodeMap& nodes, const std::string& target, NumericTarget numericTarget);

  [[nodiscard]] bool isProgramStreamClass(std::string_view mediaClass);
  // QEMU's libvirt PipeWire backend (node.name "qemu-system-<arch>") is a program stream that needs
  // special handling: it sets target.object and never sets application.name.
  [[nodiscard]] bool isQemuStreamNode(const PipeWireNodeData& nd);
  // The application streams pavucontrol lists.
  [[nodiscard]] bool isProgramOutputNode(const PipeWireNodeData& nd);

} // namespace pipewire_state
