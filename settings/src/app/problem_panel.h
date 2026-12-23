#pragma once

#include "app/config_sync.h"
#include "ui/controls/flex.h"

#include <memory>
#include <vector>

namespace pollen {
  // Lists what keeps settings from loading or saving, with the ways out.
  std::unique_ptr<Flex> problemPanel(const std::vector<ConfigSync::Problem>& problems, float width);
} // namespace pollen
