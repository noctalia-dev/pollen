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
      for (std::size_t i = start; i < std::min(start + cols, def.choices.size()); ++i) {
        const auto& mode = def.choices[i];
        const bool active = mode == current;
        auto tile = box(ColorRole::SurfaceContainerLow, tileW, 161, Style::radiusLg);
        auto slot = ui::box({.styleRadius = Style::radiusLg, .width = tileW - 20, .height = 89});
        slot->addChild(layoutPreview(m_page.model, mode, slot->width(), slot->height()));
        m_previews.emplace_back(slot.get(), mode);
        place(*tile, std::move(slot), 10, 10);
        auto* label = place(
            *tile, text(optionLabel(mode), Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold), 11, 108
        );
        Glyph* check = nullptr;
        if (active) {
          check = place(*tile, icon("circle-check-filled", Style::fontSizeTitle * 1.125F), tileW - 28, 108);
        }
        auto desc =
            text(layoutDescription(mode), Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
        desc->setMaxWidth(tileW - 22);
        auto* detail = place(*tile, std::move(desc), 11, 132);
        ActionOverlayOptions options{
            .chosen = active,
            .style = kCardStyle,
            .parts = {{label}, {detail, ColorRole::OnSurfaceVariant}, {check, ColorRole::Primary}}
        };
        if (m_controls.controlEnabled(def)) {
          addActionOverlay(
              *tile,
              [this, mode] {
                m_page.navigation.clearHighlight();
                m_controls.change(setting("layout.mode"), mode);
              },
              std::move(options)
          );
        } else {
          applyItemState(*tile, {.chosen = active, .enabled = false}, options.parts, options.style);
          tile->setOpacity(Style::disabledAlpha);
        }
        band->addChild(std::move(tile));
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
