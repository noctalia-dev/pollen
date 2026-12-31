#pragma once

#include "shell/controls/reorder.h"

struct BarConfig;
class ConfigService;

namespace pollen::desktop::bar {
  [[nodiscard]] bool canMoveWidget(const BarConfig& bar, shell::reorder::Move move);
  [[nodiscard]] bool moveWidget(ConfigService& config, const BarConfig& bar, shell::reorder::Move move);
} // namespace pollen::desktop::bar
