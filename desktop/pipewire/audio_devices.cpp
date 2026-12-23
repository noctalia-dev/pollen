#include "pipewire/audio_devices.h"

#include "pipewire/pipewire_service.h"

#include <algorithm>
#include <tuple>

namespace audio = pollen::desktop::ipc::audio;

std::string audioDeviceLabel(const AudioNode& node) { return !node.description.empty() ? node.description : node.name; }

std::vector<audio::Device> audioDevices(std::span<const AudioNode> nodes, std::uint32_t defaultId) {
  std::vector<audio::Device> devices;
  devices.reserve(nodes.size());
  for (const auto& node : nodes) {
    // Keep an unplugged default visible until WirePlumber selects a replacement.
    if (node.available || node.id == defaultId) {
      devices.push_back({node.id, node.name, audioDeviceLabel(node), node.available});
    }
  }
  std::ranges::sort(devices, [](const auto& a, const auto& b) {
    return std::tie(a.label, a.id) < std::tie(b.label, b.id);
  });
  return devices;
}

bool matchesAudioDevice(const AudioState& state, const audio::Request& request) {
  const auto& nodes = request.input ? state.sources : state.sinks;
  const auto node = std::ranges::find(nodes, request.id, &AudioNode::id);
  // A device can disappear, lose default status or have its ID reused mid-drag. See testAudioDeviceChanges.
  if (node == nodes.end() || !node->available || node->name != request.name) {
    return false;
  }
  const auto defaultId = request.input ? state.defaultSourceId : state.defaultSinkId;
  return std::holds_alternative<audio::Select>(request.change) || node->id == defaultId;
}
