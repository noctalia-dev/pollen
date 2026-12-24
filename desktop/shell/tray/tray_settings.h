#pragma once

#include "shell/bar/widgets/tray_widget_definition.h"

#include <optional>
#include <string>
#include <string_view>

namespace tray {

  // Tray surfaces opened without a source widget use this config name.
  inline constexpr std::string_view kCanonicalTrayWidgetName = "tray";

  struct ResolvedTrayOptions {
    TrayWidget::Options options;
    WidgetBackgroundSpec background;
    std::optional<float> drawerItemSize;
    std::optional<float> drawerBackgroundOpacity;
  };

  ResolvedTrayOptions resolvedTrayOptions(const Config& config, const BarConfig& bar, const std::string& widgetName);

} // namespace tray
