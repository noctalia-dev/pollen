#include "dbus/mpris/mpris_ipc.h"

#include "cli/schema_msg.h"
#include "dbus/mpris/mpris_service.h"
#include "ipc/ipc_arg_parse.h"
#include "ipc/ipc_service.h"

#include <optional>

namespace mpris {

  void registerIpc(IpcService& ipc, MprisService& service) {
    ipc.bindCycle(pollen::desktop::cli::msg::media, [&service](const IpcService::Args& args) -> IpcService::Result {
      const auto& parts = args.positionals;
      const auto action = parts.front();
      if (action == "volume-set") {
        if (parts.size() != 2) {
          return std::unexpected("media volume-set requires <value>");
        }
        const auto amount = pollen::desktop::ipc::parseNormalizedOrPercent(parts[1]);
        if (!amount) {
          return std::unexpected("invalid volume value (use percent like 65 or 65%, or normalized like 0.65)");
        }
        if (!service.setVolumeActive(*amount)) {
          return std::unexpected("no active player or volume unsupported");
        }
        return {};
      }
      if (action == "volume-up" || action == "volume-down") {
        const auto step =
            parts.size() == 1 ? std::optional<float>(0.05F) : pollen::desktop::ipc::parseNormalizedOrPercent(parts[1]);
        if (!step) {
          return std::unexpected("invalid volume step (use percent like 5 or 5%, or normalized like 0.05)");
        }
        if (!service.adjustVolumeActive(*step, action == "volume-up" ? 1.0F : -1.0F)) {
          return std::unexpected("no active player or volume unsupported");
        }
        return {};
      }
      if (parts.size() != 1) {
        return std::unexpected("only media volume actions accept a value or step");
      }
      if (action == "next-player" || action == "previous-player") {
        if (!service.cycleActivePlayer(action == "next-player" ? 1 : -1)) {
          return std::unexpected("no media players available");
        }
        return {};
      }
      if (action == "next" && !service.nextActive()) {
        return std::unexpected("no active player or Next unsupported");
      }
      if (action == "previous" && !service.previousActive()) {
        return std::unexpected("no active player or Previous unsupported");
      }
      if (action == "toggle" && !service.playPauseActive()) {
        return std::unexpected("no active player or PlayPause unsupported");
      }
      if (action == "play" && !service.playActive()) {
        return std::unexpected("no active player or Play unsupported");
      }
      if (action == "pause" && !service.pauseActive()) {
        return std::unexpected("no active player or Pause unsupported");
      }
      if (action == "stop" && !service.stopActive()) {
        return std::unexpected("no active player or Stop unsupported");
      }
      return {};
    });
  }
} // namespace mpris
