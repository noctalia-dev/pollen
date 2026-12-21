#pragma once

#include "config/config_service.h"
#include "shell/dialogs/dialog_popup_host.h"

inline DialogPopupSettingsProvider dialogPopupSettings(const ConfigService& config) {
  return [&config] { return DialogPopupSettings{.uiScale = config.config().accessibility.uiScale}; };
}
