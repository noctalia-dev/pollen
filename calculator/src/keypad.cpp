#include "keypad.h"

#include "core/input/key_chord.h"
#include "core/input/key_symbols.h"
#include "expression_input.h"
#include "i18n/i18n.h"
#include "text_fit.h"
#include "ui/builders.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>

namespace calc {
  using namespace std::chrono_literals;
  namespace {
    constexpr std::array<std::string_view, 23> basicKeys{"(", ")", "Ans", "backspace", "AC", "±", "%", "÷",
                                                         "7", "8", "9",   "×",         "4",  "5", "6", "−",
                                                         "1", "2", "3",   "+",         "0",  ".", "="};
    constexpr std::array<std::string_view, 36> programmerGrid{"&", "|", "^", "~",   "<<",        ">>", "A", "B", "AC",
                                                              "±", "%", "÷", "C",   "D",         "7",  "8", "9", "×",
                                                              "E", "F", "4", "5",   "6",         "−",  "(", ")", "1",
                                                              "2", "3", "+", "Ans", "backspace", "0",  "",  "=", ""};
  } // namespace

  void Keypad::build(Box& root, std::string_view decimal, const std::function<void(const std::string&)>& press) {
    for (const auto label : basicKeys) {
      const std::string key(label);
      const bool slim = m_keys.size() < 4;
      const bool op = isOperation(key);
      const bool action = key == "AC" || key == "±" || key == "%";
      const auto variant = slim ? ButtonVariant::Ghost : key == "=" ? ButtonVariant::Primary : ButtonVariant::Default;
      const float size = key == "Ans" || key == "AC" ? 16.F : slim ? 19.F : op || key == "=" ? 25.F : 21.F;
      auto button = ui::button(
          {.font = TextFont{.size = size, .weight = FontWeight::Medium, .features = "tnum"},
           .variant = variant,
           .padding = 0.F,
           .styleRadius = Style::radiusLg,
           .onClick = [press, key] { press(key); }}
      );
      if (key == "backspace") {
        button->setGlyph("backspace");
        button->setGlyphSize(22.F);
        button->setTooltip(i18n::tr("calculator.backspace"));
      } else {
        button->setText(key == "." ? decimal : key);
      }
      if (key == "Ans" || key == "AC" || key == "±") {
        button->setTooltip(
            i18n::tr(
                key == "Ans"      ? "calculator.answer"
                    : key == "AC" ? "calculator.clear"
                                  : "calculator.sign"
            )
        );
      }
      if (op) {
        button->setCustomPalette(
            Button::surfacePalette(colorSpecFromRole(ColorRole::PrimaryContainer), ColorRole::OnPrimaryContainer)
        );
      } else if (action) {
        button->setCustomPalette(
            Button::surfacePalette(colorSpecFromRole(ColorRole::SurfaceContainerHigh), ColorRole::Primary)
        );
      }
      m_keys.push_back({.value = key, .button = button.get()});
      root.addChild(std::move(button));
    }

    for (std::size_t i = 0; i < scientificKeys.size(); ++i) {
      auto button = ui::button(
          {.font = TextFont{.size = 15.F, .weight = FontWeight::Medium},
           .padding = 0.F,
           .styleRadius = Style::radiusLg,
           .onClick = [this, press, index = m_keys.size()] {
             const auto& value = m_keys[index].value;
             if (value == "2nd") {
               setSecond(!m_second);
             } else {
               press(value);
             }
           }}
      );
      button->setCustomPalette(
          Button::surfacePalette(colorSpecFromRole(ColorRole::SurfaceContainerHigh), ColorRole::Primary)
      );
      m_keys.push_back({.button = button.get()});
      root.addChild(std::move(button));
    }
    setSecond(false);

    for (const auto value : programmerGrid) {
      if (value.empty() || std::ranges::contains(basicKeys, value)) {
        continue;
      }
      const auto label = value == "&" ? "AND"
          : value == "|"              ? "OR"
          : value == "^"              ? "XOR"
          : value == "~"              ? "NOT"
                                      : value;
      auto button = ui::button(
          {.text = std::string(label),
           .font = TextFont{.size = label.size() == 1 ? 18.F : 13.F, .weight = FontWeight::Medium},
           .padding = 0.F,
           .styleRadius = Style::radiusLg,
           .onClick = [press, value] { press(std::string(value)); }}
      );
      button->setCustomPalette(
          Button::surfacePalette(colorSpecFromRole(ColorRole::SurfaceContainerHigh), ColorRole::Primary)
      );
      m_keys.push_back({.value = std::string(value), .button = button.get()});
      root.addChild(std::move(button));
    }
    for (auto& key : m_keys) {
      if (const auto* label = key.button->label()) {
        key.fontSize = label->font().size;
      }
    }
  }

  void Keypad::setSecond(bool second) {
    m_second = second;
    for (std::size_t i = 0; i < scientificKeys.size(); ++i) {
      const auto& pair = scientificKeys[i];
      const auto& function = second && !pair.second.input.empty() ? pair.second : pair.first;
      auto& key = m_keys[basicKeys.size() + i];
      key.value = function.input;
      key.button->setText(function.label);
      key.button->setTooltip(i18n::tr(function.tooltip));
      if (key.value == "2nd") {
        key.button->setSelected(second);
      }
    }
  }

  void Keypad::arrange(Renderer& renderer, const LayoutRect& area, bool visible, Segmented* angles, int base) {
    const bool scientific = angles != nullptr;
    const bool wide = scientific && area.width >= 496.F;
    const bool stacked = scientific && !wide;
    const float gap = stacked || base ? 4.F : 7.F;
    const float slimH = std::clamp(
        std::round(area.height * (stacked ? 0.095F : 0.12F)), scientific ? Style::controlHeightSm : 0.F, 40.F
    );
    const float angleW = scientific ? std::min(134.F, std::round(area.width / 3.F)) : 0.F;
    if (angles && visible) {
      angles->setFontSize(fitText(renderer, "Deg", {.size = 13.F}, angleW / 2 - 18.F, slimH - 4.F).size);
      angles->arrange(renderer, {area.x, area.y, angleW, slimH});
    }
    const float top = area.y + slimH + gap;
    const float height = area.height - slimH;
    const float row = stacked ? std::min(42.F, std::round(height / 9.F)) : 0.F;
    const float offset = wide ? std::round((area.width + gap) * 3 / 7) : 0.F;
    auto place = [&](Key& key, int cell, int columns, LayoutRect grid, int rows, int span = 1, int columnsWide = 1) {
      const float stepX = (grid.width + gap) / static_cast<float>(columns);
      const float stepY = (grid.height + gap) / static_cast<float>(rows);
      const auto x = static_cast<float>(cell % columns);
      const auto y = static_cast<float>(cell / columns);
      const float left = std::round(x * stepX), right = std::round((x + static_cast<float>(columnsWide)) * stepX) - gap;
      const float upper = std::round(y * stepY), lower = std::round((y + static_cast<float>(span)) * stepY) - gap;
      auto& button = *key.button;
      if (auto* label = button.label()) {
        label->setFont(
            fitText(renderer, label->text(), label->font().sized(key.fontSize), right - left - 4.F, lower - upper - 1.F)
        );
      }
      button.setControlHeight(lower - upper);
      button.arrange(renderer, {grid.x + left, grid.y + upper, right - left, lower - upper});
    };
    constexpr auto basicCount = basicKeys.size();
    for (std::size_t i = 0; i < m_keys.size(); ++i) {
      auto& key = m_keys[i];
      const bool extra = i >= basicCount && i < basicCount + scientificKeys.size();
      if (base && !extra) {
        const auto* const cell = std::ranges::find(programmerGrid, key.value);
        key.button->setVisible(visible && cell != programmerGrid.end());
        if (key.button->visible()) {
          if (key.value == "%") {
            key.button->setTooltip(i18n::tr("calculator.remainder"));
          }
          const auto digit = std::string_view("0123456789ABCDEF").find(key.value);
          key.button->setEnabled(digit == std::string_view::npos || digit < static_cast<std::size_t>(base));
          place(
              key, static_cast<int>(cell - programmerGrid.begin()), 6, area, 6, key.value == "+" ? 2 : 1,
              key.value == "0" ? 2 : 1
          );
        }
        continue;
      }
      key.button->setVisible(visible && (i < basicCount || (scientific && extra)));
      if (i < basicCount) {
        key.button->setEnabled(true);
      }
      if (!key.button->visible()) {
        continue;
      }
      if (key.value == "%") {
        key.button->setTooltip("");
      }
      if (i < 4) {
        const float indent = scientific ? angleW + gap : 0.F;
        place(key, static_cast<int>(i), 4, {area.x + indent, area.y, area.width - indent, slimH}, 1);
      } else if (i < basicCount) {
        place(
            key, static_cast<int>(i) - 4, 4,
            {area.x + offset, top + 3 * row, area.width - offset, height - 3 * row - gap}, 5, key.value == "+" ? 2 : 1
        );
      } else if (wide) {
        place(key, scientificKeys[i - basicCount].wideCell, 3, {area.x, top, offset - gap, height - gap}, 5);
      } else {
        place(key, static_cast<int>(i - basicCount), 5, {area.x, top, area.width, 3 * row - gap}, 3);
      }
    }
  }

  std::string Keypad::valueFor(const KeyboardEvent& e, std::string_view decimal) {
    if (KeySymbol::isEscape(e.sym)) {
      return "AC";
    }
    if (e.modifiers & (KeyMod::Ctrl | KeyMod::Alt | KeyMod::Super)) {
      return {};
    }
    if (KeySymbol::isBackspace(e.sym)) {
      return "backspace";
    }
    if (e.sym == XKB_KEY_KP_Decimal || e.sym == XKB_KEY_KP_Separator || (e.utf32 == ',' && decimal == ",")) {
      return ".";
    }
    switch (e.utf32) {
    case '*':
    case U'×':
      return "×";
    case '-':
    case U'−':
      return "−";
    case '/':
    case U'÷':
    case U'∕':
      return "÷";
    default:
      if (e.utf32 < 128 && std::string_view("0123456789.()+%=").contains(static_cast<char>(e.utf32))) {
        return std::string(1, static_cast<char>(e.utf32));
      }
      return {};
    }
  }

  void Keypad::release() {
    for (auto& key : m_keys) {
      key.held.clear();
      key.release.stop();
      key.button->setPressedVisual(false);
    }
  }

  void Keypad::highlight(const KeyboardEvent& e, std::string_view value, const InputArea* focus) {
    const bool activate = !e.modifiers && KeySymbol::isEnterOrSpace(e.sym);
    for (auto& key : m_keys) {
      // Match releases by physical key even when Shift was released first.
      if (!e.pressed) {
        if (std::erase(key.held, e.key) && key.held.empty()) {
          // A quick tap can arrive in the same frame as its release.
          key.release.start(60ms, [button = key.button] { button->setPressedVisual(false); });
        }
        continue;
      }
      if ((key.value == value && key.button->visible()) || (activate && focus == key.button->inputArea())) {
        key.release.stop();
        key.held.push_back(e.key);
        key.button->setPressedVisual(true);
        return;
      }
    }
  }

} // namespace calc
