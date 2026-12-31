#include "memory_bar.h"

#include "i18n/i18n.h"
#include "ui/builders.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace calc {
  void MemoryBar::build(
      Box& root, Box& display, const std::function<void(MemoryAction)>& update,
      const std::function<void(const std::string&)>& recall
  ) {
    display.addChild(
        ui::label(
            {.out = &m_label,
             .font = {.size = Style::fontSizeCaption, .weight = FontWeight::Medium},
             .color = colorSpecFromRole(ColorRole::Primary),
             .maxLines = 1,
             .ellipsize = TextEllipsize::End}
        )
    );
    const auto add = [this, &root](const char* text, const char* tooltip, std::function<void()> action) {
      auto button = ui::button(
          {.text = text,
           .font = TextFont{.size = 13.F, .weight = FontWeight::Medium},
           .controlHeight = 32.F,
           .variant = ButtonVariant::Ghost,
           .tooltip = i18n::tr(tooltip),
           .padding = 0.F,
           .onClick = std::move(action)}
      );
      m_keys.push_back(button.get());
      root.addChild(std::move(button));
      return m_keys.back();
    };
    m_clear = add("MC", "calculator.memory-clear", [update] { update(MemoryAction::Clear); });
    m_recall = add("MR", "calculator.memory-recall", [this, recall] {
      if (m_value) {
        recall(m_value->recall);
      }
    });
    add("M+", "calculator.memory-add", [update] { update(MemoryAction::Add); });
    add("M−", "calculator.memory-subtract", [update] { update(MemoryAction::Subtract); });
    add("MS", "calculator.memory-store", [update] { update(MemoryAction::Store); });
  }

  void MemoryBar::arrange(Renderer& renderer, const LayoutRect& area, bool visible, bool hasPreview) {
    const float step = area.width / static_cast<float>(m_keys.size());
    for (std::size_t i = 0; i < m_keys.size(); ++i) {
      auto* key = m_keys[i];
      key->setVisible(visible);
      key->setEnabled(!m_busy && (key == m_clear || key == m_recall ? m_value.has_value() : hasPreview));
      key->arrange(renderer, {area.x + std::round(static_cast<float>(i) * step), area.y, step, area.height});
    }
  }

  float MemoryBar::arrangeLabel(Renderer& renderer, const LayoutRect& area, std::string_view hint, float maxWidth) {
    m_label->setVisible(m_value.has_value());
    if (!m_value) {
      return 0.F;
    }
    const auto& value = m_value->recall.size() < m_value->text.size() ? m_value->recall : m_value->text;
    const auto caption = "M  " + value;
    const float reserve = renderer.measureText(hint, {.size = 14.F}).width + Style::spaceSm;
    const float limit = std::min(maxWidth, area.width - 10.F - reserve);
    m_label->setText(renderer.measureText(caption, m_label->font()).width <= limit ? caption : "M");
    const auto label = m_label->Node::measure(renderer, {});
    m_label->arrange(renderer, {area.x, area.y + (area.height - label.height) / 2, label.width, label.height});
    return label.width + 10;
  }

  bool MemoryBar::begin(MemoryAction action, bool hasPreview) {
    if (m_busy || (action != MemoryAction::Clear && !hasPreview)) {
      return false;
    }
    m_busy = true;
    return true;
  }

  std::optional<Problem> MemoryBar::complete(Result result) {
    m_busy = false;
    if (!result) {
      return std::move(result.error());
    }
    if (result->recall.empty()) {
      m_value.reset();
      m_label->clearTooltip();
      m_recall->setTooltip(i18n::tr("calculator.memory-recall"));
    } else {
      m_value = std::move(*result);
      m_label->setTooltip(m_value->text);
      m_recall->setTooltip(m_value->text);
    }
    return std::nullopt;
  }
} // namespace calc
