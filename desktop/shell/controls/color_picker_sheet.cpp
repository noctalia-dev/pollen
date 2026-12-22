#include "shell/controls/color_picker_sheet.h"

#include "i18n/i18n.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

ColorPickerSheet::ColorPickerSheet(float chromeScale) : m_chromeScale(std::max(0.1F, chromeScale)) {
  setDirection(FlexDirection::Vertical);
  setAlign(FlexAlign::Stretch);
  setGap(Style::spaceMd * m_chromeScale);
  setPadding(Style::spaceSm * m_chromeScale);

  auto headerRow = ui::row({
      .align = FlexAlign::Center,
      .gap = Style::spaceSm * m_chromeScale,
  });
  headerRow->addChild(
      ui::label({
          .out = &m_title,
          .text = i18n::tr("ui.dialogs.color-picker.title"),
          .fontSize = Style::fontSizeTitle * m_chromeScale,
          .fontWeight = FontWeight::Bold,
          .color = colorSpecFromRole(ColorRole::Primary),
      })
  );
  headerRow->addChild(ui::spacer());
  headerRow->addChild(
      ui::button({
          .glyph = "close",
          .glyphSize = Style::fontSizeBody * m_chromeScale,
          .variant = ButtonVariant::Default,
          .minWidth = Style::controlHeightSm * m_chromeScale,
          .minHeight = Style::controlHeightSm * m_chromeScale,
          .padding = Style::spaceXs * m_chromeScale,
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = m_chromeScale,
          .onClick = [this] {
            if (m_onCancel) {
              m_onCancel();
            }
          },
      })
  );
  addChild(std::move(headerRow));

  auto picker = std::make_unique<ColorPicker>();
  picker->setScale(m_chromeScale);
  m_picker = picker.get();
  addChild(std::move(picker));

  addChild(
      ui::row(
          {
              .align = FlexAlign::Center,
              .justify = FlexJustify::End,
              .gap = Style::spaceSm * m_chromeScale,
          },
          ui::button({
              .text = i18n::tr("common.actions.cancel"),
              .variant = ButtonVariant::Secondary,
              .minWidth = 92.0F * m_chromeScale,
              .minHeight = Style::controlHeight * m_chromeScale,
              .paddingV = Style::spaceSm * m_chromeScale,
              .paddingH = Style::spaceMd * m_chromeScale,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = m_chromeScale,
              .onClick =
                  [this] {
                    if (m_onCancel) {
                      m_onCancel();
                    }
                  },
          }),
          ui::button({
              .text = i18n::tr("common.actions.apply"),
              .variant = ButtonVariant::Primary,
              .minWidth = 92.0F * m_chromeScale,
              .minHeight = Style::controlHeight * m_chromeScale,
              .paddingV = Style::spaceSm * m_chromeScale,
              .paddingH = Style::spaceMd * m_chromeScale,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = m_chromeScale,
              .onClick = [this] {
                if (m_picker != nullptr && m_onApply) {
                  m_onApply(m_picker->color());
                }
              },
          })
      )
  );
}

InputArea* ColorPickerSheet::initialFocusArea() const noexcept {
  return m_picker != nullptr ? m_picker->primaryInputArea() : nullptr;
}

void ColorPickerSheet::setTitle(std::string_view title) {
  if (m_title != nullptr) {
    m_title->setText(title.empty() ? i18n::tr("ui.dialogs.color-picker.title") : std::string(title));
  }
}

void ColorPickerSheet::setPickerColumnWidth(float width) {
  if (m_picker != nullptr) {
    m_picker->setPickerWidth(width);
  }
}

float ColorPickerSheet::preferredDialogWidth(float scale) { return 340.0F * std::max(0.1F, scale); }

float ColorPickerSheet::preferredDialogHeight(float dialogWidth, float scale) {
  const float s = std::max(0.1F, scale);
  const float pad = Style::spaceSm * s;
  const float innerW = std::max(160.0F, dialogWidth - 2.0F * pad);
  const float pickerColH = ColorPicker::intrinsicColumnHeight(innerW, s);
  const float titleH = Style::fontSizeTitle * s * 1.3F;
  const float actionsH = Style::controlHeight * s + 2.0F * Style::spaceSm * s;
  const float gapMd = Style::spaceMd * s;
  return 2.0F * pad + titleH + pickerColH + actionsH + 2.0F * gapMd;
}
