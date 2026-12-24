#pragma once

#include "pollen-desktop-ipc/recording.h"
#include "shell/bar/widget_definition.h"

struct RecorderWidgetOptions {
  bool hideInactive = false;
};

inline const pollen::desktop::bar::WidgetDefinition<RecorderWidgetOptions>& recorderWidgetDefinition() {
  namespace rec = pollen::desktop::ipc::recording;
  static const pollen::desktop::bar::WidgetDefinition<RecorderWidgetOptions> definition{
      .type = rec::widgetType,
      .fields = {pollen::desktop::bar::field<&RecorderWidgetOptions::hideInactive>({
          .key = rec::hideInactive,
          .presentation = settings::WidgetSettingPresentation{
              .descriptionKey = "settings.widgets.settings.hide-inactive.recording-description"
          },
      })},
  };
  return definition;
}

inline const pollen::desktop::bar::WidgetDefinition<RecorderWidgetOptions>& replayWidgetDefinition() {
  namespace rec = pollen::desktop::ipc::recording;
  static const pollen::desktop::bar::WidgetDefinition<RecorderWidgetOptions> definition{
      .type = rec::replayWidgetType,
      .fields = {pollen::desktop::bar::field<&RecorderWidgetOptions::hideInactive>({
          .key = rec::hideInactive,
          .presentation = settings::WidgetSettingPresentation{
              .descriptionKey = "settings.widgets.settings.hide-inactive.recording-description"
          },
      })},
  };
  return definition;
}
