#include "system/brightness/brightness_ipc.h"

#include "config/config_types.h"
#include "ipc/ipc_arg_parse.h"
#include "ipc/ipc_service.h"
#include "umbriel/compositor_platform.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <dirent.h>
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
    CompositorPlatform& platform = context.platform;
    const WaylandConnection& wayland = context.wayland;
    auto rescanForMissingControl = std::move(context.rescanForMissingControl);
    auto onBatchChange = std::move(context.onBatchChange);

    auto resolveTargets = [&service, &platform, &wayland, &ipc, rescanForMissingControl](
                              std::string_view token, std::vector<std::string>& ids, std::string& error
                          ) -> bool {
      if (!service.available()) {
        if (rescanForMissingControl) {
          rescanForMissingControl(nullptr);
        }
        error = "error: brightness control unavailable\n";
        return false;
      }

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
          output = platform.activeToplevelOutput();
        }
        if (output == nullptr) {
          output = platform.preferredInteractiveOutput();
        }
        if (output == nullptr) {
          error = "error: could not resolve the current output\n";
          return false;
        }
        const auto* display = service.findByOutput(output);
        if (display == nullptr) {
          error = "error: current output has no brightness control\n";
          return false;
        }
        if (!display->controllable && rescanForMissingControl) {
          rescanForMissingControl(display);
        }
        appendUnique(display->id);
        return true;
      }

      if (token == "all" || token == "*") {
        for (const auto& display : service.displays()) {
          if (display.controllable) {
            appendUnique(display.id);
          }
        }
        return !ids.empty();
      }

      if (const auto* display = service.findDisplay(std::string(token)); display != nullptr) {
        if (!display->controllable) {
          if (rescanForMissingControl) {
            rescanForMissingControl(display);
          }
          error = "error: brightness target '" + std::string(token) + "' has no brightness control\n";
          return false;
        }
        appendUnique(display->id);
        return true;
      }

      for (const auto& output : wayland.outputs()) {
        if (!outputMatchesSelector(std::string(token), output)) {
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

      if (!ids.empty()) {
        return true;
      }

      error = "error: unknown brightness target '" + std::string(token) + "'";
      if (service.available()) {
        error += " (available: " + joinBrightnessDisplayIds(service) + ")";
      }
      error += '\n';
      return false;
    };

    auto applyToTargets = [&service, resolveTargets, onBatchChange](const std::string& target, auto&& apply) {
      std::vector<std::string> ids;
      std::string error;
      if (!resolveTargets(target, ids, error)) {
        return error;
      }

      const bool isBatch = ids.size() > 1 && onBatchChange;
      if (isBatch) {
        onBatchChange(BrightnessService::BatchChangePhase::Begin);
      }

      for (const auto& id : ids) {
        const auto* display = service.findDisplay(id);
        if (display == nullptr || !display->controllable) {
          continue;
        }
        apply(*display);
      }

      if (isBatch) {
        onBatchChange(BrightnessService::BatchChangePhase::End);
      }
      return std::string("ok\n");
    };

    ipc.bind(noctalia::cli::msg::brightnessSet, [&service, applyToTargets](const std::string& args) -> std::string {
      const auto parts = noctalia::ipc::splitWords(args);
      if (parts.empty() || parts.size() > 2) {
        return "error: brightness-set requires <value> or <target> <value>\n";
      }

      std::string target = "current";
      std::string valueToken = parts[0];
      if (parts.size() == 2) {
        target = parts[0];
        valueToken = parts[1];
      }

      const auto amount = noctalia::ipc::parseNormalizedOrPercent(valueToken);
      if (!amount.has_value()) {
        return "error: invalid brightness value (use percent like 65 or 65%, or normalized like 0.65)\n";
      }

      return applyToTargets(target, [&service, amount](const BrightnessDisplay& display) {
        service.setBrightness(display.id, *amount);
      });
    });

    auto registerDeltaHandler = [&service, &ipc, applyToTargets](const noctalia::cli::Command& command, float dir) {
      const std::string_view commandName = command.name;
      ipc.bind(command, [&service, applyToTargets, commandName, dir](const std::string& args) -> std::string {
        const auto parts = noctalia::ipc::splitWords(args);
        if (parts.size() > 2) {
          return "error: " + std::string(commandName) + " accepts at most [target] [step]\n";
        }

        std::string target = "current";
        std::optional<float> step = kDefaultBrightnessStep;
        if (parts.size() == 1) {
          const auto maybeStep = noctalia::ipc::parseNormalizedOrPercent(parts[0]);
          if (maybeStep.has_value()) {
            step = maybeStep;
          } else {
            target = parts[0];
          }
        } else if (parts.size() == 2) {
          target = parts[0];
          step = noctalia::ipc::parseNormalizedOrPercent(parts[1]);
        }

        if (!step.has_value()) {
          return "error: invalid brightness step (use percent like 5 or 5%, or normalized like 0.05)\n";
        }

        return applyToTargets(target, [&service, step, dir](const BrightnessDisplay& display) {
          service.setBrightness(display.id, display.brightness + dir * *step);
        });
      });
    };

    registerDeltaHandler(noctalia::cli::msg::brightnessUp, 1.0F);
    registerDeltaHandler(noctalia::cli::msg::brightnessDown, -1.0F);

    ipc.bind(
        noctalia::cli::msg::brightnessListBacklightDevices,
        [](const std::string& /*args*/) -> std::string {
          const std::string backlightDir = "/sys/class/backlight";
          DIR* dir = ::opendir(backlightDir.c_str());
          if (dir == nullptr) {
            return "error: no backlight devices available\n";
          }
          std::string result;
          while (auto* entry = ::readdir(dir)) {
            const std::string name = entry->d_name;
            if (name == "." || name == "..") {
              continue;
            }
            result += name + "\n";
          }
          ::closedir(dir);
          return result.empty() ? "error: no backlight devices available\n" : result;
        },
        IpcService::HandlerOptions{.actionEditorVisibility = IpcService::ActionEditorVisibility::Hidden}
    );
  }

} // namespace brightness
