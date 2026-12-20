#include "shell/bar/widgets/caffeine_widget_definition.h"

const pollen::desktop::bar::WidgetDefinition<std::monostate>& caffeineWidgetDefinition() {
  static const pollen::desktop::bar::WidgetDefinition<std::monostate> definition{
      .type = "caffeine",
  };
  return definition;
}
