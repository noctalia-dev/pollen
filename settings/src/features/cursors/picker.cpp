#include "features/cursors/picker.h"

#include "features/cursors/themes.h"
#include "render/core/texture_manager.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/select.h"
#include "ui/picker_field.h"
#include "ui/ui_parts.h"

namespace pollen::cursors {
  std::unique_ptr<Node> picker(
      Renderer& renderer, std::unique_ptr<Input> custom, float width, std::function<void()> layout,
      std::function<void(const std::string&)> apply
  ) {
    const auto& current = custom->value();
    const auto themes = installed(current);
    StringList labels{i18n::tr("settings.options.system-default")}, ids{""};
    for (const auto& [label, id] : themes.choices) {
      ids.push_back(id);
      labels.push_back(label);
    }
    const auto index = static_cast<std::size_t>(std::ranges::find(ids, themes.current) - ids.begin());
    labels.push_back(i18n::tr("settings.controls.custom"));
    custom->setVisible(index == ids.size());
    custom->setPlaceholder(i18n::tr("settings.controls.cursor-name"));

    const float fitted = parts::selectWidth(renderer, labels, width);
    auto block = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceSm, .width = fitted});
    block->addChild(
        ui::select({
            .options = std::move(labels),
            .selectedIndex = index,
            .fontSize = Style::fontSizeCaption,
            .notifyOnReselect = current.empty(),
            .enabled = custom->enabled(),
            .width = fitted,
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
    for (const auto& art : themes.samples) {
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
              i18n::tr("settings.controls.preview-unavailable"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant
          )
      );
    }
    block->addChild(std::move(custom));
    block->addChild(std::move(strip));
    return block;
  }
} // namespace pollen::cursors
