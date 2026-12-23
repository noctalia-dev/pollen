#include "pipewire/pipewire_ipc.h"

#include "cli/schema_msg.h"
#include "config/config_service.h"
#include "ipc/ipc_arg_parse.h"
#include "ipc/ipc_service.h"
#include "pipewire/pipewire_service.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/recording.h"

#include <algorithm>
#include <optional>
#include <string_view>

namespace {

  constexpr auto kVolumeStepDefault = 0.05F;

  struct Endpoint {
    bool mic;
    const char* missing;
  };

  constexpr Endpoint kSpeaker{false, "no default output"};
  constexpr Endpoint kMic{true, "no default input"};

  const AudioNode* endpointNode(const PipeWireService& service, const Endpoint& endpoint) {
    return endpoint.mic ? service.defaultSource() : service.defaultSink();
  }

  IpcService::Result
  setVolume(PipeWireService& service, const Endpoint& endpoint, float maxVolume, std::string_view value) {
    if (endpointNode(service, endpoint) == nullptr) {
      return std::unexpected(endpoint.missing);
    }
    const auto amount = pollen::desktop::ipc::parseNormalizedOrPercent(value, maxVolume * 100.0F);
    if (!amount) {
      return std::unexpected("invalid volume value (use percent like 65 or 65%, or normalized like 0.65)");
    }
    const float volume = std::clamp(*amount, 0.0F, maxVolume);
    endpoint.mic ? service.setMicVolume(volume) : service.setVolume(volume);
    return {};
  }

  IpcService::Result stepVolume(
      PipeWireService& service, const Endpoint& endpoint, float direction, float maxVolume, const IpcService::Args& args
  ) {
    if (endpointNode(service, endpoint) == nullptr) {
      return std::unexpected(endpoint.missing);
    }
    const auto step = args.positionals.empty()
        ? std::optional<float>(kVolumeStepDefault)
        : pollen::desktop::ipc::parseNormalizedOrPercent(args.positionals.front(), maxVolume * 100.0F);
    if (!step) {
      return std::unexpected("invalid volume step (use percent like 5 or 5%, or normalized like 0.05)");
    }
    endpoint.mic ? service.stepMicVolume(*step, direction, maxVolume) : service.stepVolume(*step, direction, maxVolume);
    return {};
  }

  IpcService::Result toggleMute(PipeWireService& service, const Endpoint& endpoint) {
    const auto* node = endpointNode(service, endpoint);
    if (node == nullptr) {
      return std::unexpected(endpoint.missing);
    }
    endpoint.mic ? service.setMicMuted(!node->muted) : service.setMuted(!node->muted);
    return {};
  }

} // namespace

namespace pipewire_ipc {

  void registerIpc(IpcService& ipc, const ConfigService& config, PipeWireService& service) {
    namespace msg = pollen::desktop::cli::msg;
    const auto maxVolume = [&config] { return maxAudioVolume(config.config().audio); };

    ipc.bindRequest(
        pollen::desktop::ipc::cmd::recordingInputs, [&service](const nlohmann::json&) -> IpcService::Result {
          auto inputs = nlohmann::json::object();
          for (const auto& source : service.state().sources) {
            if (source.available && pollen::desktop::ipc::recording::validMicrophone(source.name)) {
              inputs[source.name] = audioDeviceLabel(source);
            }
          }
          return inputs;
        }
    );

    ipc.bind(msg::volumeSet, [&service, maxVolume](const IpcService::Args& args) {
      return setVolume(service, kSpeaker, maxVolume(), args.positionals.front());
    });
    ipc.bind(msg::volumeUp, [&service, maxVolume](const IpcService::Args& args) {
      return stepVolume(service, kSpeaker, 1.0F, maxVolume(), args);
    });
    ipc.bind(msg::volumeDown, [&service, maxVolume](const IpcService::Args& args) {
      return stepVolume(service, kSpeaker, -1.0F, maxVolume(), args);
    });
    ipc.bind(msg::volumeMuteToggle, [&service](const IpcService::Args&) { return toggleMute(service, kSpeaker); });
    ipc.bind(msg::micVolumeSet, [&service, maxVolume](const IpcService::Args& args) {
      return setVolume(service, kMic, maxVolume(), args.positionals.front());
    });
    ipc.bind(msg::micVolumeUp, [&service, maxVolume](const IpcService::Args& args) {
      return stepVolume(service, kMic, 1.0F, maxVolume(), args);
    });
    ipc.bind(msg::micVolumeDown, [&service, maxVolume](const IpcService::Args& args) {
      return stepVolume(service, kMic, -1.0F, maxVolume(), args);
    });
    ipc.bind(msg::micMuteToggle, [&service](const IpcService::Args&) { return toggleMute(service, kMic); });
  }

} // namespace pipewire_ipc
