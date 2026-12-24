#include "system/brightness/brightness_ipc.h"

#include "config/config_types.h"
#include "ipc/ipc_arg_parse.h"
#include "ipc/ipc_service.h"
#include "shell/wayland/foreign_toplevels.h"
#include "system/brightness/backlight_sysfs.h"
#include "umbriel/desktop_state.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brightness {

  namespace {

    constexpr float kDefaultBrightnessStep = 0.05F;

    std::string joinBrightnessDisplayIds(const BrightnessService& service) {
      std::string out;
      for (const auto& display : service.displays()) {
        if (!display.controllable) {
          continue;
        }
        if (!out.empty()) {
          out += ", ";
        }
        out += display.id;
      }
      return out;
    }

  } // namespace

  void registerIpc(IpcService& ipc, IpcContext context) {
    BrightnessService& service = context.service;
    umbriel::DesktopState& platform = context.platform;
    const WaylandConnection& wayland = context.wayland;
    auto rescanForMissingControl = std::move(context.rescanForMissingControl);
    auto onBatchChange = std::move(context.onBatchChange);

    auto resolveTargets = [&service, &platform, &wayland, &ipc, rescanForMissingControl](
                              std::string_view token
                          ) -> std::expected<std::vector<std::string>, std::string> {
      if (!service.available()) {
        if (rescanForMissingControl) {
          rescanForMissingControl(nullptr);
        }
        return std::unexpected("brightness control unavailable");
      }

      std::vector<std::string> ids;
      auto appendUnique = [&ids](const std::string& id) {
        if (!std::ranges::contains(ids, id)) {
          ids.push_back(id);
        }
      };

      if (token.empty() || token == "current") {
        // A bar widget gesture means the monitor that widget is on, not wherever focus happens to be.
        wl_output* output = nullptr;
        if (const auto& inv = ipc.invocationContext(); inv.has_value()) {
          output = inv->output;
        }
        if (output == nullptr) {
          output = platform.wayland().extension<ForeignToplevels>().activeToplevelOutput();
        }
        if (output == nullptr) {
          output = platform.preferredInteractiveOutput();
        }
        if (output == nullptr) {
          return std::unexpected("could not resolve the current output");
        }
        const auto* display = service.findByOutput(output);
        if (display == nullptr) {
          return std::unexpected("current output has no brightness control");
        }
        if (!display->controllable && rescanForMissingControl) {
          rescanForMissingControl(display);
        }
        ids.push_back(display->id);
        return ids;
      }

      if (token == "all" || token == "*") {
        for (const auto& display : service.displays()) {
          if (display.controllable) {
            appendUnique(display.id);
          }
        }
        return ids;
      }

      const std::string target(token);
      if (const auto* display = service.findDisplay(target); display != nullptr) {
        if (!display->controllable) {
          if (rescanForMissingControl) {
            rescanForMissingControl(display);
          }
          return std::unexpected("brightness target '" + target + "' has no brightness control");
        }
        ids.push_back(display->id);
        return ids;
      }

      for (const auto& output : wayland.outputs()) {
        if (!outputMatchesSelector(target, output)) {
          continue;
        }
        if (const auto* display = service.findByOutput(output.output); display != nullptr) {
          if (!display->controllable) {
            if (rescanForMissingControl) {
              rescanForMissingControl(display);
            }
            continue;
          }
          appendUnique(display->id);
        }
      }

      if (ids.empty()) {
        return std::unexpected(
            "unknown brightness target '" + target + "' (available: " + joinBrightnessDisplayIds(service) + ")"
        );
      }
      return ids;
    };

    auto applyToTargets = [&service, resolveTargets,
                           onBatchChange](std::string_view target, auto&& apply) -> IpcService::Result {
      auto ids = resolveTargets(target);
      if (!ids) {
        return std::unexpected(std::move(ids.error()));
      }

      const bool isBatch = ids->size() > 1 && onBatchChange;
      if (isBatch) {
        onBatchChange(BrightnessService::BatchChangePhase::Begin);
      }

      for (const auto& id : *ids) {
        const auto* display = service.findDisplay(id);
        if (display == nullptr || !display->controllable) {
          continue;
        }
        apply(*display);
      }

      if (isBatch) {
        onBatchChange(BrightnessService::BatchChangePhase::End);
      }
      return {};
    };

    ipc.bind(
        pollen::desktop::cli::msg::brightnessSet,
        [&service, applyToTargets](const IpcService::Args& args) -> IpcService::Result {
          const auto& parts = args.positionals;
          const auto target = parts.size() == 2 ? parts.front() : "current";
          const auto amount = pollen::desktop::ipc::parseNormalizedOrPercent(parts.back());
          if (!amount) {
            return std::unexpected("invalid brightness value (use percent like 65 or 65%, or normalized like 0.65)");
          }

          return applyToTargets(target, [&service, amount](const BrightnessDisplay& display) {
            service.setBrightness(display.id, *amount);
          });
        }
    );

    auto registerDeltaHandler = [&service, &ipc,
                                 applyToTargets](const pollen::desktop::cli::Command& command, float dir) {
      ipc.bind(command, [&service, applyToTargets, dir](const IpcService::Args& args) -> IpcService::Result {
        const auto& parts = args.positionals;
        std::string_view target = "current";
        std::optional<float> step = kDefaultBrightnessStep;
        if (parts.size() == 1) {
          const auto maybeStep = pollen::desktop::ipc::parseNormalizedOrPercent(parts[0]);
          if (maybeStep.has_value()) {
            step = maybeStep;
          } else {
            target = parts[0];
          }
        } else if (parts.size() == 2) {
          target = parts[0];
          step = pollen::desktop::ipc::parseNormalizedOrPercent(parts[1]);
        }

        if (!step.has_value()) {
          return std::unexpected("invalid brightness step (use percent like 5 or 5%, or normalized like 0.05)");
        }

        return applyToTargets(target, [&service, step, dir](const BrightnessDisplay& display) {
          service.setBrightness(display.id, display.brightness + dir * *step);
        });
      });
    };

    registerDeltaHandler(pollen::desktop::cli::msg::brightnessUp, 1.0F);
    registerDeltaHandler(pollen::desktop::cli::msg::brightnessDown, -1.0F);

    ipc.bind(
        pollen::desktop::cli::msg::brightnessListBacklightDevices, [](const IpcService::Args&) -> IpcService::Result {
          auto names = sysfs::listDeviceNames();
          if (names.empty()) {
            return std::unexpected("no backlight devices available");
          }
          return names;
        }
    );
  }

} // namespace brightness
