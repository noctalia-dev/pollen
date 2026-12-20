#include "shell/bar/widgets/text_widget_definition.h"

const pollen::desktop::bar::WidgetDefinition<TextWidget::Options>& textWidgetDefinition() {
  using pollen::desktop::bar::field;
  using Options = TextWidget::Options;

  static const pollen::desktop::bar::WidgetDefinition<Options> definition{
      .type = "text",
      .fields = {
          field<&Options::text>({
              .key = "text",
          }),
      },
  };
  return definition;
}
