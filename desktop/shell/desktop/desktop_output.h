#pragma once

#include "wayland/wayland_outputs.h"

namespace desktop_output {
  // Only xdg-output reports the compositor's post-transform, fractionally scaled logical size.
  inline bool usableOutput(const WaylandOutput& output) {
    return output.done && output.output != nullptr && output.logicalWidth > 0 && output.logicalHeight > 0;
  }

  inline const WaylandOutput* outputAtGlobalPoint(const WaylandOutputs& outputs, double x, double y) {
    for (const auto& output : outputs) {
      if (!usableOutput(output)) {
        continue;
      }
      const double localX = x - output.logicalX;
      const double localY = y - output.logicalY;
      if (localX >= 0
          && localY >= 0
          && localX < output.effectiveLogicalWidth()
          && localY < output.effectiveLogicalHeight()) {
        return &output;
      }
    }
    return nullptr;
  }

} // namespace desktop_output
