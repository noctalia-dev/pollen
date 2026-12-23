#include "features/displays/monitors.h"

#include "wayland/wayland_outputs.h"

#include <format>

namespace pollen {
  std::vector<Monitor> connectedMonitors(const WaylandOutputs& outputs) {
    std::vector<Monitor> monitors;
    for (const auto& output : outputs) {
      if (output.connectorName.empty()) {
        continue;
      }
      Monitor monitor{.name = output.connectorName, .width = output.logicalWidth, .height = output.logicalHeight};
      if (output.logicalWidth > 0 && output.logicalHeight > 0) {
        monitor.position = {output.logicalX, output.logicalY};
      }
      const auto& transforms = setting("output.transform").choices;
      const auto transform = static_cast<std::size_t>(output.effectiveTransform());
      if (transform < transforms.size()) {
        monitor.defaults["output.transform"] = transforms[transform];
      }
      if (output.width > 0 && output.height > 0) {
        monitor.defaults["output.mode"] = std::format("{} × {}", output.width, output.height);
      }
      monitor.defaults["output.scale"] = std::format("{:g}%", output.configuredScale() * 100);
      monitors.push_back(std::move(monitor));
    }
    return monitors;
  }
} // namespace pollen
