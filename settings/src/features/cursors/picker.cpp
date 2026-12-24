#include "features/cursors/picker.h"

#include "features/cursors/themes.h"
#include "render/core/texture_manager.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/picker_field.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <ranges>

namespace pollen::cursors {
  std::unique_ptr<Node> picker(
      Renderer& renderer, std::unique_ptr<Input> custom, float width, std::function<void()> layout,
      std::function<void(const std::string&)> apply
  ) {
    const auto& current = custom->value();
    const auto themes = installed(current);
    custom->setVisible(
        !themes.current.empty() && !std::ranges::contains(themes.choices | std::views::values, themes.current)
    );
    custom->setPlaceholder(i18n::tr("settings.controls.cursor-name"));

    auto select = parts::themeField(
        renderer, themes.choices, themes.current, current.empty(), width, custom->enabled(), std::move(apply),
        [field = custom.get(), layout = std::move(layout)] {
          field->setVisible(true);
          layout();
        }
    );
    auto strip = parts::row(Style::spaceSm);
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
    auto field = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceSm, .width = select->width()});
    field->addChild(std::move(select));
    field->addChild(std::move(custom));
    auto line = parts::row(Style::spaceMd);
    line->addChild(std::move(strip));
    line->addChild(std::move(field));
    return line;
  }
} // namespace pollen::cursors
