#include "pipewire/pipewire_ipc.h"

#include "cli/schema_msg.h"
#include "config/config_service.h"
#include "ipc/ipc_arg_parse.h"
#include "ipc/ipc_service.h"
#include "pipewire/pipewire_service.h"

#include <algorithm>
#include <optional>
#include <string>

namespace {

  constexpr auto kVolumeStepDefault = 0.05F;
  constexpr auto kParseVolumeValueError =
      "error: invalid volume value (use percent like 65 or 65%, or normalized like 0.65)\n";
  constexpr auto kParseVolumeStepError =
      "error: invalid volume step (use percent like 5 or 5%, or normalized like 0.05)\n";

  struct Endpoint {
    bool mic;
    const char* setCommand; // for the usage error
    const char* missing;
  };

  constexpr Endpoint kSpeaker{false, "volume-set", "error: no default output\n"};
  constexpr Endpoint kMic{true, "mic-volume-set", "error: no default input\n"};

  const AudioNode* endpointNode(const PipeWireService& service, const Endpoint& endpoint) {
    return endpoint.mic ? service.defaultSource() : service.defaultSink();
  }

  std::string setVolume(PipeWireService& service, const Endpoint& endpoint, float maxVolume, const std::string& args) {
    const auto parts = noctalia::ipc::splitWords(args);
    if (parts.size() != 1) {
      return std::string("error: ") + endpoint.setCommand + " requires <value>\n";
    }
    if (endpointNode(service, endpoint) == nullptr) {
      return endpoint.missing;
    }
    const auto amount = noctalia::ipc::parseNormalizedOrPercent(parts[0], maxVolume * 100.0F);
    if (!amount.has_value()) {
      return kParseVolumeValueError;
    }
    const float volume = std::clamp(*amount, 0.0F, maxVolume);
    endpoint.mic ? service.setMicVolume(volume) : service.setVolume(volume);
    return "ok\n";
  }

  std::string stepVolume(
      PipeWireService& service, const Endpoint& endpoint, const char* command, float direction, float maxVolume,
      const std::string& args
  ) {
    const auto parts = noctalia::ipc::splitWords(args);
    if (parts.size() > 1) {
      return std::string("error: ") + command + " accepts at most one optional [step]\n";
    }
    if (endpointNode(service, endpoint) == nullptr) {
      return endpoint.missing;
    }
    const auto step = parts.empty() ? std::optional<float>(kVolumeStepDefault)
                                    : noctalia::ipc::parseNormalizedOrPercent(parts[0], maxVolume * 100.0F);
    if (!step.has_value()) {
      return kParseVolumeStepError;
    }
    endpoint.mic ? service.stepMicVolume(*step, direction, maxVolume) : service.stepVolume(*step, direction, maxVolume);
    return "ok\n";
  }

  std::string toggleMute(PipeWireService& service, const Endpoint& endpoint) {
    const auto* node = endpointNode(service, endpoint);
    if (node == nullptr) {
      return endpoint.missing;
    }
    endpoint.mic ? service.setMicMuted(!node->muted) : service.setMuted(!node->muted);
    return "ok\n";
  }

} // namespace

namespace pipewire_ipc {

  void registerIpc(IpcService& ipc, const ConfigService& config, PipeWireService& service) {
    namespace msg = noctalia::cli::msg;
    const auto maxVolume = [&config] { return maxAudioVolume(config.config().audio); };

    ipc.bind(msg::volumeSet, [&service, maxVolume](const std::string& args) {
      return setVolume(service, kSpeaker, maxVolume(), args);
    });
    ipc.bind(msg::volumeUp, [&service, maxVolume](const std::string& args) {
      return stepVolume(service, kSpeaker, "volume-up", 1.0F, maxVolume(), args);
    });
    ipc.bind(msg::volumeDown, [&service, maxVolume](const std::string& args) {
      return stepVolume(service, kSpeaker, "volume-down", -1.0F, maxVolume(), args);
    });
    ipc.bind(msg::volumeMute, [&service](const std::string&) { return toggleMute(service, kSpeaker); });
    ipc.bind(msg::micVolumeSet, [&service, maxVolume](const std::string& args) {
      return setVolume(service, kMic, maxVolume(), args);
    });
    ipc.bind(msg::micVolumeUp, [&service, maxVolume](const std::string& args) {
      return stepVolume(service, kMic, "mic-volume-up", 1.0F, maxVolume(), args);
    });
    ipc.bind(msg::micVolumeDown, [&service, maxVolume](const std::string& args) {
      return stepVolume(service, kMic, "mic-volume-down", -1.0F, maxVolume(), args);
    });
    ipc.bind(msg::micMute, [&service](const std::string&) { return toggleMute(service, kMic); });
  }

} // namespace pipewire_ipc
