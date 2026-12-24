#include "features/cursors/picker.h"

#include "features/cursors/themes.h"
#include "render/core/texture_manager.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/select.h"
#include "ui/ui_parts.h"

namespace pollen::cursors {
  std::unique_ptr<Node> picker(
      Renderer& renderer, std::unique_ptr<Input> custom, float width, std::function<void()> layout,
      std::function<void(const std::string&)> apply
  ) {
    const auto themes = installed();
    const auto& current = custom->value();
    StringList labels{i18n::tr("settings.options.system-default")}, ids{""};
    for (const auto& theme : themes) {
      ids.push_back(theme.id);
      const bool duplicate = std::ranges::count(themes, theme.label, &Theme::label) > 1;
      labels.push_back(duplicate ? theme.label + " (" + theme.id + ")" : theme.label);
    }
    const auto index = static_cast<std::size_t>(std::ranges::find(ids, current) - ids.begin());
    labels.push_back(i18n::tr("settings.controls.custom"));
    custom->setVisible(index == ids.size());
    custom->setPlaceholder(i18n::tr("settings.controls.cursor-name"));

    auto block = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceSm, .width = width});
    block->addChild(
        ui::select({
            .options = std::move(labels),
            .selectedIndex = index,
            .fontSize = Style::fontSizeCaption,
            .enabled = custom->enabled(),
            .width = width,
            .height = Style::controlHeight,
            .onSelectionChanged = [field = custom.get(), ids = std::move(ids), layout = std::move(layout),
                                   apply = std::move(apply)](std::size_t i, std::string_view) {
              if (i == ids.size()) {
                field->setVisible(true);
                layout();
              } else {
                apply(ids.at(i));
              }
            },
        })
    );
    auto strip = parts::row(Style::spaceSm);
    strip->setJustify(FlexJustify::Center);
    for (const auto& art : samples(themes, current)) {
      auto image = ui::image({.fit = ImageFit::Contain, .width = 24, .height = 24});
      if (image->setSourceRaw(
              renderer, art.rgba.data(), art.rgba.size(), art.width, art.height, art.width * 4, PixmapFormat::RGBA
          )) {
        strip->addChild(std::move(image));
      }
    }
    if (strip->children().empty()) {
      strip->addChild(
          parts::text(
              i18n::tr("settings.controls.cursor-preview-unavailable"), Style::fontSizeCaption,
              ColorRole::OnSurfaceVariant
          )
      );
    }
    block->addChild(std::move(custom));
    block->addChild(std::move(strip));
    return block;
  }
} // namespace pollen::cursors
