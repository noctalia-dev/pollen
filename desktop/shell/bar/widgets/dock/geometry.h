#pragma once

#include "shell/bar/widgets/dock/options.h"

#include <optional>
#include <span>

namespace shell::dock {
  struct Metrics {
    float cross;
    float icon;
    float pitch;
    float pad;
    int outset;
    bool magnified;
    bool operator==(const Metrics&) const = default;
  };

  Metrics metrics(const DockWidgetOptions& options, float thickness, float scale, float capsuleFraction, float border);

  struct LensItem {
    float center = 0;
    float zoom = 1;
    float shift = 0;
  };

  // Returns true until all icons have reached their target size.
  bool animateRun(std::span<LensItem> run, const Metrics& size, std::optional<float> pointer, float peak, float blend);

  struct Viewport {
    float width;
    float button;
    bool collapsed;
    float limit;
  };
  Viewport viewport(float natural, float available, float pitch);
} // namespace shell::dock
