#include "ui/dialogs/place_icon_dialog.h"

#include "i18n/i18n.h"
#include "ui/builders.h"
#include "ui/controls/glyph_picker.h"
#include "ui/dialogs/dialog_chrome.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <utility>

namespace {
  std::string categoryName(std::string_view id) {
    std::string name(id);
    for (std::size_t i = 0; i < name.size(); ++i) {
      if (name[i] == '-') {
        name[i] = ' ';
      } else if (i == 0 || name[i - 1] == ' ') {
        name[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[i])));
      }
    }
    return name;
  }
} // namespace

PlaceIconDialog::PlaceIconDialog(
    std::string_view initialGlyph, const std::function<void(std::string)>& submit, std::function<void()> cancel
) {
  setDirection(FlexDirection::Vertical);
  setAlign(FlexAlign::Stretch);
  luciole::applyDialogStyle(*this);
  addChild(luciole::dialogHeader(i18n::tr("rename.icon.title"), "apps", cancel));

  auto picker = std::make_unique<GlyphPicker>(GlyphPicker::Labels{
      .search = i18n::tr("settings.glyph-picker.search-placeholder"),
      .allCategories = i18n::tr("settings.glyph-picker.all-categories"),
      .category = categoryName,
  });
  picker->setFlexGrow(1.0F);
  m_picker = picker.get();
  addChild(std::move(picker));
  addChild(
      ui::label({
          .out = &m_selectedName,
          .text = i18n::tr("settings.glyph-picker.no-selection"),
          .font = {.size = Style::fontSizeCaption},
          .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          .maxLines = 1,
      })
  );
  addChild(
      ui::row(
          {.align = FlexAlign::Center, .justify = FlexJustify::End, .gap = Style::spaceSm},
          ui::button({
              .out = &m_resetButton,
              .text = i18n::tr("settings.glyph-picker.reset"),
              .variant = ButtonVariant::Default,
              .onClick = [submit] { submit({}); },
          }),
          ui::spacer(),
          ui::button({
              .text = i18n::tr("common.cancel"),
              .variant = ButtonVariant::Default,
              .minWidth = 80.0F,
              .onClick = std::move(cancel),
          }),
          ui::button({
              .out = &m_applyButton,
              .text = i18n::tr("settings.glyph-picker.confirm"),
              .enabled = false,
              .variant = ButtonVariant::Primary,
              .minWidth = 88.0F,
              .onClick = [this, submit] { submit(m_picker->glyph()); },
          })
      )
  );
  m_picker->setOnGlyphChanged([this](const std::string& name) {
    m_applyButton->setEnabled(m_resetButton->enabled() && !name.empty());
    m_selectedName->setText(name.empty() ? i18n::tr("settings.glyph-picker.no-selection") : name);
    m_selectedName->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
  });
  m_picker->setGlyph(initialGlyph);
}

InputArea* PlaceIconDialog::initialFocusArea() const noexcept { return m_picker->primaryInputArea(); }

void PlaceIconDialog::setEnabled(bool enabled) {
  m_picker->setHitTestVisible(enabled);
  m_picker->setExcludeSubtreeFromTabOrder(!enabled);
  m_picker->primaryInputArea()->setEnabled(enabled);
  m_resetButton->setEnabled(enabled);
  m_applyButton->setEnabled(enabled && !m_picker->glyph().empty());
  setOpacity(enabled ? 1.0F : 0.55F);
}

void PlaceIconDialog::showError(std::string_view message) {
  m_selectedName->setText(message);
  m_selectedName->setColor(colorSpecFromRole(ColorRole::Error));
}

LayoutSize PlaceIconDialog::doMeasure(Renderer& renderer, const LayoutConstraints& constraints) {
  auto measured = Flex::doMeasure(renderer, constraints);
  // The grid has no intrinsic height. Prefer a viewport but allow short windows to shrink it.
  measured.height = std::max(measured.height, 540.0F);
  return constraints.constrain(measured);
}
