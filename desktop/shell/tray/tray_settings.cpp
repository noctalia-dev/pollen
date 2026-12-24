#include "shell/tray/tray_settings.h"

#include <algorithm>

namespace tray {

  ResolvedTrayOptions resolvedTrayOptions(const Config& config, const BarConfig& bar, const std::string& widgetName) {
    const auto widgetConfig = pollen::desktop::config::resolveBarWidget(config, bar, widgetName);
    const TrayWidgetDefinitionContext context{
        .barPosition = bar.position, .inlineEntryGap = static_cast<float>(bar.widgetSpacing)
    };

    ResolvedTrayOptions resolved{
        .options = trayWidgetDefinition().resolve(&widgetConfig, widgetName, context),
        .background = resolveWidgetBackgroundSpec(bar, &widgetConfig),
    };
    // The drawer distinguishes an omitted item size from the schema default. Keep
    // that single presence check beside the definition-owned resolution.
    if (widgetConfig.hasSetting("drawer_item_size")) {
      resolved.drawerItemSize = static_cast<float>(resolved.options.drawerItemSize);
    }
    if (widgetConfig.hasSetting("drawer_background_opacity")) {
      resolved.drawerBackgroundOpacity =
          std::clamp(static_cast<float>(resolved.options.drawerBackgroundOpacity), 0.0F, 1.0F);
    }
    return resolved;
  }

} // namespace tray
