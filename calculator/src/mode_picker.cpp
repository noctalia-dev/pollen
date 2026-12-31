#include "mode_picker.h"

#include "i18n/i18n.h"
#include "ui/builders.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace calc {
  namespace {
    struct Choice {
      Mode mode;
      const char* text;
      const char* icon;
    };
    constexpr std::array choices{
        Choice{Mode::Basic, "calculator.basic", "calculator"},
        Choice{Mode::Scientific, "calculator.scientific", "function"},
        Choice{Mode::Programmer, "calculator.programmer", "binary"}
    };
  } // namespace

  std::optional<Mode> ModePicker::shortcut(std::uint32_t sym) {
    for (const auto first : {XKB_KEY_1, XKB_KEY_KP_1}) {
      const auto index = sym - static_cast<std::uint32_t>(first);
      if (index < choices.size()) {
        return choices[index].mode;
      }
    }
    return std::nullopt;
  }

  void ModePicker::build(Box& root, const std::function<void(Mode)>& choose) {
    auto tabs =
        ui::segmented({.out = &m_tabs, .fontSize = 13.F, .compact = true, .onChange = [choose](std::size_t index) {
                         choose(choices[index].mode);
                       }});
    for (const auto& choice : choices) {
      const auto name = i18n::tr(choice.text);
      const auto index = tabs->addOption(name, choice.icon);
      tabs->segmentButton(index)->setGlyphSize(18.F);
      tabs->segmentButton(index)->setTooltip(name + "  Ctrl+" + std::to_string(index + 1));
    }
    root.addChild(std::move(tabs));
  }

  InputArea* ModePicker::focusArea() const { return m_tabs->focusArea(); }

  const InputArea* ModePicker::hintFor(const InputArea* area) const {
    return area == focusArea() ? m_tabs->segmentButton(m_tabs->selectedIndex())->inputArea() : area;
  }

  void ModePicker::arrange(Renderer& renderer, Mode mode, const LayoutRect& rect) {
    m_tabs->setSelectedIndexSilently(
        static_cast<std::size_t>(std::ranges::find(choices, mode, &Choice::mode) - choices.begin())
    );
    // Divide the space left after measuring the labels evenly between the tabs.
    std::array<float, choices.size()> widths{};
    float remaining = rect.width - static_cast<float>(choices.size() - 1) * Style::borderWidth;
    for (std::size_t i = 0; i < choices.size(); ++i) {
      const auto* label = m_tabs->segmentButton(i)->label();
      widths[i] = std::ceil(renderer.measureText(label->text(), label->font()).width);
      remaining -= widths[i];
    }
    const float padding = remaining / static_cast<float>(choices.size());
    const bool icons = padding < 2 * Style::spaceSm + 2.F;
    for (std::size_t i = 0; i < choices.size(); ++i) {
      auto* button = m_tabs->segmentButton(i);
      if (button->glyph()->visible() != icons || button->label()->visible() == icons) {
        button->glyph()->setVisible(icons);
        button->label()->setVisible(!icons);
      }
      button->setFlexGrow(icons ? 1.F : widths[i] + padding);
    }
    m_tabs->arrange(renderer, rect);
  }
} // namespace calc
