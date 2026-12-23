#pragma once

#include "pollen-desktop-ipc/recording.h"
#include "shell/bar/widget_definition.h"

#include <variant>

inline const pollen::desktop::bar::WidgetDefinition<std::monostate>& recorderWidgetDefinition() {
  static const pollen::desktop::bar::WidgetDefinition<std::monostate> definition{
      .type = pollen::desktop::ipc::recording::widgetType,
  };
  return definition;
}

inline const pollen::desktop::bar::WidgetDefinition<std::monostate>& replayWidgetDefinition() {
  static const pollen::desktop::bar::WidgetDefinition<std::monostate> definition{
      .type = pollen::desktop::ipc::recording::replayWidgetType,
  };
  return definition;
}
