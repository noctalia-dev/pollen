#include "shell/bar/widgets/brightness_widget_definition.h"

#include "shell/bar/glyph_value_definition.h"

const pollen::desktop::bar::WidgetDefinition<BrightnessWidget::Options>& brightnessWidgetDefinition() {
  using pollen::desktop::bar::field;
  using pollen::desktop::bar::glyphPositionField;
  using pollen::desktop::bar::peekDelayField;
  using pollen::desktop::bar::peekField;
  using pollen::desktop::bar::whenAllTrue;
  using Options = BrightnessWidget::Options;

  static const pollen::desktop::bar::WidgetDefinition<Options> definition{
      .type = "brightness",
      .fields =
          {
              field<&Options::showGlyph>({
                  .key = "show_glyph",
              }),
              field<&Options::showLabel>({
                  .key = "show_label",
              }),
              glyphPositionField<Options>(whenAllTrue({"show_glyph", "show_label"})),
              peekField<Options>(whenAllTrue({"show_glyph", "show_label"})),
              peekDelayField<Options>(whenAllTrue({"show_glyph", "show_label"})),
              field<&Options::showWhenUnavailable>({
                  .key = "show_when_unavailable",
              }),
          },
      .validateOptions = [](const Options& options) -> std::optional<std::string> {
        if (!options.showGlyph && !options.showLabel) {
          return "show_glyph and show_label cannot both be false";
        }
        return std::nullopt;
      },
  };
  return definition;
}
