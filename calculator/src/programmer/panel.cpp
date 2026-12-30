#include "panel.h"

#include "i18n/i18n.h"
#include "text_fit.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"

#include <algorithm>
#include <cmath>

namespace calc::programmer {
  void Panel::build(Box& root, Box& display, const std::function<void(Format)>& change) {
    root.addChild(
        ui::segmented(
            {.out = &m_widths,
             .fontSize = 13.F,
             .compact = true,
             .equalSegmentWidths = true,
             .onChange = [this, change](std::size_t i) { change({format.base, widths[i], format.isSigned}); }}
        )
    );
    root.addChild(
        ui::segmented(
            {.out = &m_sign,
             .options = {{{i18n::tr("calculator.signed")}, {i18n::tr("calculator.unsigned")}}},
             .fontSize = 13.F,
             .compact = true,
             .equalSegmentWidths = true,
             .onChange = [this, change](std::size_t i) { change({format.base, format.bits, i == 0}); }}
        )
    );
    for (std::size_t i = 0; i < widths.size(); ++i) {
      m_widths->addOption(std::to_string(widths[i]));
      m_widths->segmentButton(i)->setPadding(0.F, 2.F);
      m_widths->segmentButton(i)->setMinHeight(0.F);
    }
    for (std::size_t i = 0; i < 2; ++i) {
      m_sign->segmentButton(i)->setPadding(0.F, 2.F);
      m_sign->segmentButton(i)->setMinHeight(0.F);
    }
    for (std::size_t i = 0; i < bases.size(); ++i) {
      auto& row = m_rows[i];
      Label* label = nullptr;
      const auto base = bases[i].value;
      auto content = ui::row(
          {.align = FlexAlign::Center, .paddingH = 8.F, .styleRadius = Style::radiusMd},
          ui::label(
              {.out = &label,
               .text = std::string(bases[i].label),
               .font = {.size = 12.F, .weight = FontWeight::SemiBold}}
          ),
          ui::label(
              {.out = &row.value,
               .font = {.size = 14.F, .family = "monospace"},
               .maxLines = 2,
               .textAlign = TextAlign::End,
               .flexGrow = 1.F}
          )
      );
      auto item = ui::actionItem(
          std::move(content), [this, change, base] { change({base, format.bits, format.isSigned}); },
          {.style = {.restFill = colorSpecFromRole(ColorRole::SurfaceContainerLow)},
           .parts = {{label, ColorRole::OnSurfaceVariant}, {row.value}}}
      );
      row.item = item.get();
      display.addChild(std::move(item));
    }
  }

  void Panel::show(std::optional<Word> value, std::string_view status) {
    for (std::size_t i = 0; i < bases.size(); ++i) {
      const Format target{bases[i].value, format.bits, format.isSigned};
      m_rows[i].text = value ? target.print(*value) : target == format ? status : "";
      m_rows[i].value->setFont({.size = 14.F, .family = value ? "monospace" : ""});
    }
  }

  float Panel::arrange(Renderer& renderer, bool visible, float toolbarY, float width, float height) {
    m_widths->setVisible(visible);
    m_sign->setVisible(visible);
    for (auto& row : m_rows) {
      row.item->setVisible(visible);
    }
    if (!visible) {
      return 0.F;
    }

    m_widths->setSelectedIndexSilently(
        static_cast<std::size_t>(std::ranges::find(widths, format.bits) - widths.begin())
    );
    m_sign->setSelectedIndexSilently(format.isSigned ? 0 : 1);
    const auto signWidth = std::clamp(std::round(width * 0.47F), 148.F, 200.F);
    const float widthsWidth = std::min(218.F, width - signWidth - 8);
    const auto metrics = renderer.measureText(std::to_string(widths.back()), {.size = Style::fontSizeCaption});
    const float controlsH =
        std::clamp(std::ceil(metrics.bottom - metrics.top) + 2 * Style::spaceXs, 24.F, Style::controlHeightSm);
    const auto caption = [&](std::string_view text, float available) {
      return fitText(renderer, text, {.size = Style::fontSizeCaption}, available, controlsH - Style::spaceXs).size;
    };
    m_sign->setFontSize(
        std::min(
            caption(i18n::tr("calculator.signed"), signWidth / 2 - 8),
            caption(i18n::tr("calculator.unsigned"), signWidth / 2 - 8)
        )
    );
    const float segmentWidth = widthsWidth / static_cast<float>(widths.size()) - 6;
    float size = Style::fontSizeCaption;
    for (std::size_t i = 0; i < widths.size(); ++i) {
      size = std::min(size, caption(m_widths->segmentButton(i)->label()->text(), segmentWidth));
    }
    m_widths->setFontSize(size);
    m_widths->arrange(renderer, {12, toolbarY, widthsWidth, controlsH});
    m_sign->arrange(renderer, {12 + width - signWidth, toolbarY, signWidth, controlsH});

    const float top = 43.F;
    const auto rowH = std::floor((height - top - 6) / static_cast<float>(bases.size()));
    for (std::size_t i = 0; i < bases.size(); ++i) {
      auto& row = m_rows[i];
      row.item->setChosen(format.base == bases[i].value);
      auto text = row.text;
      auto font = row.value->font().sized(14.F);
      const auto maxWidth =
          width - 40.F - renderer.measureText(bases[i].label, {.size = 12.F, .weight = FontWeight::SemiBold}).width;
      if (bases[i].value == 2 && text.find_first_not_of("01") == text.npos) {
        const auto count = text.size();
        const bool split = count > 32 && renderer.measureText(text, font).width + 48.F > maxWidth;
        const auto group = count > 32 ? 8U : 4U;
        for (auto pos = count; pos > group; pos -= group) {
          const auto offset = pos - group;
          text.insert(offset, split && count - offset == 32 ? "\n" : " ");
        }
      }
      row.value->setFont(fitText(renderer, text, font, maxWidth, rowH - 2.F));
      row.value->setText(text);
      row.item->arrange(renderer, {6, top + static_cast<float>(i) * rowH, width - 12, rowH});
    }
    return controlsH;
  }
} // namespace calc::programmer
