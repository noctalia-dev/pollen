#include "shell/controls/glyph_picker_sheet.h"

#include "i18n/i18n.h"
#include "ui/builders.h"
#include "ui/controls/glyph_picker.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <memory>
#include <utility>

GlyphPickerSheet::GlyphPickerSheet(float chromeScale, std::string_view title) {
  const float scale = std::max(0.1F, chromeScale);
  setDirection(FlexDirection::Vertical);
  setAlign(FlexAlign::Stretch);
  setGap(Style::spaceMd * scale);
  setPadding(Style::spaceSm * scale);

  auto headerRow = ui::row({
      .align = FlexAlign::Center,
      .gap = Style::spaceSm * scale,
  });
  headerRow->addChild(
      ui::label({
          .text = std::string(title),
          .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::Bold},
          .color = colorSpecFromRole(ColorRole::Primary),
      })
  );
  headerRow->addChild(ui::spacer());
  headerRow->addChild(
      ui::button({
          .glyph = "close",
          .glyphSize = Style::fontSizeBody * scale,
          .variant = ButtonVariant::Default,
          .minWidth = Style::controlHeightSm * scale,
          .minHeight = Style::controlHeightSm * scale,
          .padding = Style::spaceXs * scale,
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = scale,
          .onClick = [this] {
            if (m_onCancel) {
              m_onCancel();
            }
          },
      })
  );
  addChild(std::move(headerRow));

  auto picker = std::make_unique<GlyphPicker>(
      GlyphPicker::Labels{
          .search = i18n::tr("ui.dialogs.glyph-picker.search-placeholder"),
          .allCategories = i18n::tr("ui.dialogs.glyph-picker.all-categories"),
          .category =
              [](std::string_view id) { return i18n::tr("ui.dialogs.glyph-picker.categories." + std::string(id)); },
      },
      scale
  );
  picker->setFlexGrow(1.0F);
  picker->setOnGlyphChanged([this](const std::string& name) { m_applyButton->setEnabled(!name.empty()); });
  m_picker = picker.get();
  addChild(std::move(picker));

  addChild(
      ui::row(
          {
              .align = FlexAlign::Center,
              .justify = FlexJustify::End,
              .gap = Style::spaceSm * scale,
          },
          ui::button({
              .text = i18n::tr("common.actions.cancel"),
              .variant = ButtonVariant::Secondary,
              .minWidth = 92.0F * scale,
              .minHeight = Style::controlHeight * scale,
              .paddingV = Style::spaceSm * scale,
              .paddingH = Style::spaceMd * scale,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = scale,
              .onClick =
                  [this] {
                    if (m_onCancel) {
                      m_onCancel();
                    }
                  },
          }),
          ui::button({
              .out = &m_applyButton,
              .text = i18n::tr("common.actions.apply"),
              .enabled = false,
              .variant = ButtonVariant::Primary,
              .minWidth = 92.0F * scale,
              .minHeight = Style::controlHeight * scale,
              .paddingV = Style::spaceSm * scale,
              .paddingH = Style::spaceMd * scale,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = scale,
              .onClick = [this] {
                if (m_onApply) {
                  m_onApply(m_picker->glyph());
                }
              },
          })
      )
  );
}

void GlyphPickerSheet::setGlyph(std::string_view name) { m_picker->setGlyph(name); }

InputArea* GlyphPickerSheet::initialFocusArea() const noexcept { return m_picker->primaryInputArea(); }

float GlyphPickerSheet::preferredDialogWidth(float scale) { return 540.0F * std::max(0.1F, scale); }

float GlyphPickerSheet::preferredDialogHeight(float scale) { return 540.0F * std::max(0.1F, scale); }
