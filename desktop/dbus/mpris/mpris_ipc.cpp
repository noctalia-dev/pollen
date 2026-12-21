#include "dbus/mpris/mpris_ipc.h"

#include "cli/schema_msg.h"
#include "dbus/mpris/mpris_service.h"
#include "ipc/ipc_arg_parse.h"
#include "ipc/ipc_service.h"

#include <optional>
#include <string>

namespace mpris {

  namespace {
    namespace msg = pollen::desktop::cli::msg;

    void bindPlayback(
        IpcService& ipc, const pollen::desktop::cli::Command& command, MprisService& service,
        bool (MprisService::*method)(), std::string error
    ) {
      ipc.bindCycle(
          command, [&service, method, error = std::move(error)](const IpcService::Args&) -> IpcService::Result {
            if (!(service.*method)()) {
              return std::unexpected(error);
            }
            return {};
          }
      );
    }

    IpcService::Result adjustVolume(MprisService& service, const IpcService::Args& args, float direction) {
      const auto step = args.positionals.empty() ? std::optional<float>(0.05F)
                                                 : pollen::desktop::ipc::parseNormalizedOrPercent(args.positionals[0]);
      if (!step) {
        return std::unexpected("invalid volume step (use percent like 5 or 5%, or normalized like 0.05)");
      }
      if (!service.adjustVolumeActive(*step, direction)) {
        return std::unexpected("no active player or volume unsupported");
      }
      return {};
    }

    IpcService::Result cyclePlayer(MprisService& service, int direction) {
      if (!service.cycleActivePlayer(direction)) {
        return std::unexpected("no media players available");
      }
      return {};
    }
  } // namespace

  void registerIpc(IpcService& ipc, MprisService& service) {
    bindPlayback(ipc, msg::mediaNext, service, &MprisService::nextActive, "no active player or Next unsupported");
    bindPlayback(
        ipc, msg::mediaPrevious, service, &MprisService::previousActive, "no active player or Previous unsupported"
    );
    bindPlayback(
        ipc, msg::mediaToggle, service, &MprisService::playPauseActive, "no active player or PlayPause unsupported"
    );
    bindPlayback(ipc, msg::mediaPlay, service, &MprisService::playActive, "no active player or Play unsupported");
    bindPlayback(ipc, msg::mediaPause, service, &MprisService::pauseActive, "no active player or Pause unsupported");
    bindPlayback(ipc, msg::mediaStop, service, &MprisService::stopActive, "no active player or Stop unsupported");
    ipc.bindCycle(msg::mediaNextPlayer, [&service](const IpcService::Args&) { return cyclePlayer(service, 1); });
    ipc.bindCycle(msg::mediaPreviousPlayer, [&service](const IpcService::Args&) { return cyclePlayer(service, -1); });
    ipc.bind(msg::mediaVolumeUp, [&service](const IpcService::Args& args) {
      return adjustVolume(service, args, 1.0F);
    });
    ipc.bind(msg::mediaVolumeDown, [&service](const IpcService::Args& args) {
      return adjustVolume(service, args, -1.0F);
    });
    ipc.bind(msg::mediaVolumeSet, [&service](const IpcService::Args& args) -> IpcService::Result {
      const auto amount = pollen::desktop::ipc::parseNormalizedOrPercent(args.positionals[0]);
      if (!amount) {
        return std::unexpected("invalid volume value (use percent like 65 or 65%, or normalized like 0.65)");
      }
      if (!service.setVolumeActive(*amount)) {
        return std::unexpected("no active player or volume unsupported");
      }
      return {};
    });
  }
} // namespace mpris
