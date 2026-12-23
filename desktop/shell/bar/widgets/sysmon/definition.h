#pragma once

#include "shell/bar/widget_definition.h"
#include "shell/bar/widgets/sysmon/options.h"

struct SysmonWidgetDefinitionContext {
  bool verticalBar = false;
};

const pollen::desktop::bar::WidgetDefinition<SysmonWidgetOptions, SysmonWidgetDefinitionContext>&
sysmonWidgetDefinition();
