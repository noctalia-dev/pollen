#pragma once

#include "shell/controls/reorder.h"

#include <string>
#include <string_view>

struct BarConfig;
class ConfigService;

namespace pollen::desktop::bar {
  bool hasMonitorLayout(const BarConfig& bar);
  std::string_view widgetEntry(const BarConfig& bar, shell::reorder::Position at);
  [[nodiscard]] bool
  addWidget(ConfigService& config, const BarConfig& bar, shell::reorder::Position at, std::string type);
  [[nodiscard]] bool removeWidget(ConfigService& config, const BarConfig& bar, shell::reorder::Position at);
  [[nodiscard]] bool canMoveWidget(const BarConfig& bar, shell::reorder::Move move);
  [[nodiscard]] bool moveWidget(ConfigService& config, const BarConfig& bar, shell::reorder::Move move);
} // namespace pollen::desktop::bar
