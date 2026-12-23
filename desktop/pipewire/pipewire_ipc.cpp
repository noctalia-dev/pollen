#include "pipewire/pipewire_ipc.h"

#include "cli/schema_msg.h"
#include "config/config_service.h"
#include "ipc/ipc_arg_parse.h"
#include "ipc/ipc_service.h"
#include "pipewire/audio_devices.h"
#include "pipewire/pipewire_service.h"
#include "pollen-desktop-ipc/audio_json.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/recording.h"
#include "system/easyeffects_service.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <string_view>

namespace {

  namespace audio = pollen::desktop::ipc::audio;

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

  audio::Endpoint
  describe(const PipeWireService& service, const Endpoint& endpoint, const EasyEffectsService* effects) {
    const auto& state = service.state();
    audio::Endpoint result;
    result.defaultId = endpoint.mic ? state.defaultSourceId : state.defaultSinkId;
    result.devices = audioDevices(endpoint.mic ? state.sources : state.sinks, result.defaultId);
    if (const auto* node = endpointNode(service, endpoint)) {
      result.volume = static_cast<int>(std::lround(node->volume * 100.0F));
      result.muted = node->muted;
      result.serial = node->serial;
      result.ports = service.portsFor(node->id);
      if (!endpoint.mic && node->balance) {
        result.speakers = audio::Speakers::Stereo;
        result.balance = static_cast<int>(std::lround(*node->balance * 100.F));
      } else if (!endpoint.mic && node->channelCount == 1) {
        result.speakers = audio::Speakers::Mono;
      }
    }
    if (effects) {
      const auto kind = endpoint.mic ? AudioEffectsProfileKind::Input : AudioEffectsProfileKind::Output;
      result.presets = effects->effectsProfiles(kind);
      result.activePreset = effects->activeEffectsProfile(kind);
    }
    return result;
  }

  bool applyChange(PipeWireService& service, const audio::Request& request) {
    const auto id = request.id;
    if (const auto* volume = std::get_if<audio::Volume>(&request.change)) {
      const auto value = static_cast<float>(volume->percent) / 100.0F;
      request.input ? service.setSourceVolume(id, value) : service.setSinkVolume(id, value);
    } else if (const auto* balance = std::get_if<audio::Balance>(&request.change)) {
      return service.setSinkBalance(id, static_cast<float>(balance->percent) / 100.F);
    } else if (const auto* mute = std::get_if<audio::Mute>(&request.change)) {
      request.input ? service.setSourceMuted(id, mute->muted) : service.setSinkMuted(id, mute->muted);
    } else {
      request.input ? service.setDefaultSource(id) : service.setDefaultSink(id);
    }
    return true;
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

  void
  registerIpc(IpcService& ipc, const ConfigService& config, PipeWireService& service, EasyEffectsService* effects) {
    namespace msg = pollen::desktop::cli::msg;
    const auto maxVolume = [&config] { return maxAudioVolume(config.config().audio); };

    const auto maxPercent = [maxVolume] { return static_cast<int>(std::lround(maxVolume() * 100.0F)); };
    ipc.bindRequest(
        pollen::desktop::ipc::cmd::audioStatus,
        [&service, effects, maxPercent,
         checkAt = std::chrono::steady_clock::time_point{}](const nlohmann::json&) mutable -> IpcService::Result {
          if (!service.coreHandle()) {
            return std::unexpected("PipeWire unavailable");
          }
          // A device change can rebuild Settings immediately. Keep those reads off the EasyEffects socket.
          const auto now = std::chrono::steady_clock::now();
          if (effects && now >= checkAt) {
            checkAt = now + std::chrono::seconds(1);
            effects->refreshProfiles();
            if (!effects->effectsProfiles(AudioEffectsProfileKind::Input).empty()
                || !effects->effectsProfiles(AudioEffectsProfileKind::Output).empty()) {
              effects->refreshActiveEffectsProfiles();
            }
          }
          return audio::Status{
              describe(service, kSpeaker, effects), describe(service, kMic, effects), maxPercent(), service.audioCards()
          };
        }
    );
    ipc.bindRequest(
        pollen::desktop::ipc::cmd::audioAction, [&service, maxPercent](const nlohmann::json& j) -> IpcService::Result {
          const auto action = audio::parseAction(j, maxPercent());
          if (!action || !service.coreHandle()) {
            return std::unexpected("invalid audio action");
          }
          if (const auto* hardware = std::get_if<audio::HardwareChange>(&*action)) {
            return service.changeHardware(*hardware);
          }
          const auto& request = std::get<audio::Request>(*action);
          if (!matchesAudioDevice(service.state(), request)) {
            return std::unexpected("audio device changed");
          }
          return applyChange(service, request);
        }
    );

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
