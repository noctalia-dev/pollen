#pragma once

#include "pipewire/pipewire_graph.h"
#include "pipewire/pipewire_service.h"

#include <optional>
#include <string>
#include <string_view>

namespace pollen::desktop::pipewire {

  struct PrivacyAudioConsumerProperties {
    std::string_view mediaClass;
    std::string_view linkGroup;
    bool nodePassive = false;
    bool streamCaptureSink = false;
    bool running = false;
  };

  // Privacy indicators represent application capture, not the internal streams used to connect
  // filters, loopbacks, or sink monitors into the PipeWire graph.
  bool isPrivacyAudioCaptureConsumer(const PrivacyAudioConsumerProperties& properties);

  bool isAudioCaptureConsumer(const PipeWireNodeData& nd);

  // Node classes the privacy indicator follows: audio capture streams and video nodes.
  bool isPrivacyCandidateClass(std::string_view mediaClass);
  // Name shown for a capturing application.
  std::string privacyAppName(const PipeWireNodeData& nd);
  // What a link from `source` to `consumer` captures: microphone, screen or camera.
  std::optional<PrivacyCaptureKind>
  classifyPrivacyCapture(const PipeWireNodeData& source, const PipeWireNodeData& consumer);

} // namespace pollen::desktop::pipewire
