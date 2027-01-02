#include "features/pages/layout_picker.h"

#include "features/pages/preview.h"
#include "ui/action_overlay.h"
#include "ui/setting_controls.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>

namespace pollen {
  using namespace parts;

  LayoutPicker::LayoutPicker(PageHost page, SettingControls& controls)
      : m_page(std::move(page)), m_controls(controls) {}

  void LayoutPicker::add(Flex& content, float width) {
    const auto& def = setting("layout.mode");
    if (!m_page.model.state.find(def.id)->supported) {
      content.addChild(m_controls.settingRow(def));
      return;
    }
    auto section = column(Style::spaceSm);
    const auto current = selected(m_page.model, def.id);
    const auto layoutDescription = [](std::string_view mode) {
      return i18n::tr("settings.layout." + StringUtils::toLower(mode));
    };
    const std::size_t cols = m_page.layout.width >= 760 ? 4 : 2;
    const float tileW = (width - static_cast<float>(cols - 1) * Style::spaceSm) / static_cast<float>(cols);
    for (std::size_t start = 0; start < def.choices.size(); start += cols) {
      auto band = row(Style::spaceSm);
      band->setAlign(FlexAlign::Stretch);
      for (std::size_t i = start; i < std::min(start + cols, def.choices.size()); ++i) {
        const auto& mode = def.choices[i];
        const bool active = mode == current;
        auto tile = ui::column(
            {.align = FlexAlign::Stretch,
             .gap = Style::spaceSm,
             .padding = 10,
             .styleRadius = Style::radiusLg,
             .minHeight = 161,
             .width = tileW}
        );
        // Redraw replaces every child, so the slot must own no internal decoration.
        auto slot = ui::node({.width = tileW - 20, .height = 89});
        slot->addChild(layoutPreview(m_page.model, mode, slot->width(), slot->height()));
        m_previews.emplace_back(slot.get(), mode);
        tile->addChild(std::move(slot));
        auto heading = row(Style::spaceXs);
        auto label = text(optionLabel(mode), Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold, 0);
        label->setFlexGrow(1);
        auto desc =
            text(layoutDescription(mode), Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
        ActionOverlayOptions options{
            .chosen = active, .style = kCardStyle, .parts = {{label.get()}, {desc.get(), ColorRole::OnSurfaceVariant}}
        };
        heading->addChild(std::move(label));
        if (active) {
          auto check = icon("circle-check-filled", Style::fontSizeTitle * 1.125F);
          options.parts.push_back({check.get(), ColorRole::Primary});
          heading->addChild(std::move(check));
        }
        tile->addChild(
            ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceXs}, std::move(heading), std::move(desc))
        );
        if (m_controls.controlEnabled(def)) {
          band->addChild(
              ui::actionItem(
                  std::move(tile),
                  [this, mode] {
                    m_page.navigation.clearHighlight();
                    m_controls.change(setting("layout.mode"), mode);
                  },
                  std::move(options)
              )
          );
        } else {
          applyItemState(*tile, {.chosen = active, .enabled = false}, options.parts, options.style);
          tile->setOpacity(Style::disabledAlpha);
          band->addChild(std::move(tile));
        }
      }
      section->addChild(std::move(band));
    }
    if (m_page.navigation.highlight() == def.id) {
      m_page.layout.highlight = section.get();
    }
    content.addChild(std::move(section));
  }

  void LayoutPicker::redraw() {
    for (auto& [slot, mode] : m_previews) {
      while (!slot->children().empty()) {
        slot->removeChild(slot->children().back().get());
      }
      slot->addChild(layoutPreview(m_page.model, mode, slot->width(), slot->height()));
    }
  }
} // namespace pollen
