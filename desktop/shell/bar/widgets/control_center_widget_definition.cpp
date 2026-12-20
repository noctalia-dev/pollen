#include "shell/bar/widgets/control_center_widget_definition.h"

#include "shell/bar/glyph_button_definition.h"

const pollen::desktop::bar::WidgetDefinition<ControlCenterWidget::Options>& controlCenterWidgetDefinition() {
  using Options = ControlCenterWidget::Options;

  static const pollen::desktop::bar::WidgetDefinition<Options> definition{
      .type = "control-center",
      .fields = pollen::desktop::bar::glyphButtonFields<Options>(),
      .glyph = [](const Options& options) { return options.glyph; },
  };
  return definition;
}
