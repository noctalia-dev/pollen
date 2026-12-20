#include "shell/bar/widgets/wallpaper_widget_definition.h"

#include "shell/bar/glyph_button_definition.h"

const pollen::desktop::bar::WidgetDefinition<WallpaperWidget::Options>& wallpaperWidgetDefinition() {
  using Options = WallpaperWidget::Options;

  static const pollen::desktop::bar::WidgetDefinition<Options> definition{
      .type = "wallpaper",
      .fields = pollen::desktop::bar::glyphButtonFields<Options>(),
      .glyph = [](const Options& options) { return options.glyph; },
  };
  return definition;
}
