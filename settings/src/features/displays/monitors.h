#pragma once

#include "model/model.h"

#include <vector>

class WaylandOutputs;

namespace pollen {
  // The connected displays with the arrangement and mode the compositor gave them.
  std::vector<Monitor> connectedMonitors(const WaylandOutputs& outputs);
} // namespace pollen
