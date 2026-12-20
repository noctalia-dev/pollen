#include "shell/bar/widgets/test_widget_definition.h"

const pollen::desktop::bar::WidgetDefinition<std::monostate>& testWidgetDefinition() {
  static const pollen::desktop::bar::WidgetDefinition<std::monostate> definition{
      .type = "test",
  };
  return definition;
}
