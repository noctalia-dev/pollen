#include "panel.h"

#include "i18n/i18n.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"
#include "util/file_utils.h"

namespace calc {
  namespace {
    struct ContextLabel {
      std::string operator()(std::monostate) const { return {}; }
      std::string operator()(Angle angle) const { return angle == Angle::Degrees ? "Deg · " : "Rad · "; }
      std::string operator()(programmer::Format format) const {
        return std::string(programmer::name(format.base))
            + " · "
            + (format.isSigned ? "i" : "u")
            + std::to_string(format.bits)
            + " · ";
      }
    };
  } // namespace

  HistoryPanel::HistoryPanel() : m_history(FileUtils::stateDir()) {}

  std::unique_ptr<Flex> HistoryPanel::build(std::function<void(const std::string&)> recall) {
    m_recall = std::move(recall);
    auto panel = ui::column(
        {.align = FlexAlign::Stretch, .gap = 8.F},
        ui::row(
            {.align = FlexAlign::Center},
            ui::label(
                {.text = i18n::tr("calculator.history"),
                 .font = {.size = Style::fontSizeTitle, .weight = FontWeight::SemiBold},
                 .color = colorSpecFromRole(ColorRole::OnSurface),
                 .flexGrow = 1.F}
            ),
            ui::button(
                {.out = &m_clear,
                 .glyph = "trash",
                 .glyphSize = 17.F,
                 .controlHeight = 32.F,
                 .variant = ButtonVariant::Ghost,
                 .tooltip = i18n::tr("calculator.clear-history"),
                 .padding = 0.F,
                 .onClick =
                     [this] {
                       m_history.clear();
                       m_dirty = true;
                       sync();
                     }}
            )
        ),
        ui::scrollView({.out = &m_list, .flexGrow = 1.F}),
        ui::column(
            {.out = &m_empty, .align = FlexAlign::Center, .justify = FlexJustify::Center, .gap = 10.F, .flexGrow = 1.F},
            ui::glyph({.glyph = "history", .glyphSize = 30.F, .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}),
            ui::label(
                {.text = i18n::tr("calculator.empty-history"),
                 .font = {.size = Style::fontSizeBody},
                 .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                 .textAlign = TextAlign::Center}
            )
        ),
        ui::label(
            {.out = &m_warning,
             .text = i18n::tr("calculator.history-error"),
             .font = {.size = Style::fontSizeCaption},
             .color = colorSpecFromRole(ColorRole::Error)}
        ),
        ui::row(
            {.align = FlexAlign::Center, .gap = 6.F, .paddingV = 4.F},
            ui::label(
                {.text = i18n::tr("calculator.remember-history"),
                 .font = {.size = Style::fontSizeBody},
                 .color = colorSpecFromRole(ColorRole::OnSurface),
                 .flexGrow = 1.F}
            ),
            ui::toggle({.out = &m_remember, .checkedImmediate = m_history.remember(), .onChange = [this](bool on) {
                          m_history.setRemember(on);
                          m_remember->setChecked(m_history.remember());
                          m_warning->setVisible(m_history.failed());
                        }})
        )
    );
    m_list->content()->setAlign(FlexAlign::Stretch);
    m_list->content()->setGap(6.F);
    return panel;
  }

  void HistoryPanel::record(Entry entry) {
    m_history.add(std::move(entry));
    m_dirty = true;
  }

  void HistoryPanel::reveal(const Node* focused) { m_list->requestScrollIntoView(focused); }

  void HistoryPanel::sync() {
    const auto& entries = m_history.entries();
    if (!m_dirty) {
      return;
    }
    m_dirty = false;
    m_clear->setEnabled(!entries.empty() || m_history.failed());
    m_warning->setVisible(m_history.failed());
    m_remember->setChecked(m_history.remember());
    m_empty->setVisible(entries.empty());
    m_list->setVisible(!entries.empty());
    auto& rows = *m_list->content();
    while (!rows.children().empty()) {
      rows.removeChild(rows.children().back().get());
    }
    for (const auto& [expression, answer, context] : entries) {
      Label* formula = nullptr;
      Label* result = nullptr;
      auto item = ui::column(
          {.align = FlexAlign::Stretch, .gap = 4.F, .paddingV = 9.F, .paddingH = 12.F, .styleRadius = Style::radiusLg},
          ui::label(
              {.out = &formula,
               .text = std::visit(ContextLabel{}, context) + expression,
               .font = {.size = Style::fontSizeBody},
               .maxLines = 1,
               .textAlign = TextAlign::End,
               .ellipsize = TextEllipsize::End}
          ),
          ui::label(
              {.out = &result,
               .text = (answer.approximate ? "≈ " : "= ") + answer.text,
               .font = {.size = 19.F, .weight = FontWeight::Medium, .features = "tnum"},
               .maxLines = 1,
               .textAlign = TextAlign::End,
               .ellipsize = TextEllipsize::End}
          )
      );
      rows.addChild(
          ui::actionItem(
              std::move(item), [this, value = answer.recall] { m_recall(value); },
              {.style = {.restFill = colorSpecFromRole(ColorRole::SurfaceContainerLow)},
               .parts = {{formula, ColorRole::OnSurfaceVariant}, {result}}}
          )
      );
    }
    m_list->requestScrollToOffset(0.F);
  }
} // namespace calc
