#include "ui/controls/radio_button.h"

#include "core/input/keybind_matcher.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/box.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <memory>

RadioButton::RadioButton() {
  auto outer = std::make_unique<Box>();
  m_outer = static_cast<Box*>(addChild(std::move(outer)));

  auto inner = std::make_unique<Box>();
  m_inner = static_cast<Box*>(addChild(std::move(inner)));

  auto area = std::make_unique<InputArea>();
  area->setOnEnter([this](const InputArea::PointerData& /*data*/) { applyState(); });
  area->setOnCancel([this] { applyState(); });
  area->setOnLeave([this] { applyState(); });
  area->setOnPress([this](const InputArea::PointerData& /*data*/) { applyState(); });
  area->setFocusable(true);
  area->setOnFocusGain([this] { applyState(); });
  area->setOnFocusLoss([this] { applyState(); });
  area->setOnKeyboardModalityChange([this] { applyState(); });
  const auto select = [this] {
    if (!m_enabled || m_checked) {
      return;
    }
    setChecked(true);
    if (m_onChange) {
      m_onChange(true);
    }
  };
  area->setOnClick([select](const auto&) { select(); });
  area->setOnKeyDown([select](const InputArea::KeyData& key) {
    if (key.pressed && KeybindMatcher::matches(KeybindAction::Validate, key.sym, key.modifiers)) {
      select();
    }
  });
  m_inputArea = static_cast<InputArea*>(addChild(std::move(area)));

  applyState();
}

void RadioButton::setChecked(bool checked) {
  if (m_checked == checked) {
    return;
  }
  m_checked = checked;
  applyState();
}

void RadioButton::setEnabled(bool enabled) {
  if (m_enabled == enabled) {
    return;
  }
  m_enabled = enabled;
  if (m_inputArea != nullptr) {
    m_inputArea->setEnabled(enabled);
  }
  applyState();
}

void RadioButton::setOnChange(std::function<void(bool)> callback) { m_onChange = std::move(callback); }

void RadioButton::setScale(float scale) {
  m_scale = std::max(0.1F, scale);
  applyState();
  markLayoutDirty();
}

bool RadioButton::hovered() const noexcept { return m_inputArea != nullptr && m_inputArea->hovered(); }

bool RadioButton::pressed() const noexcept { return m_inputArea != nullptr && m_inputArea->pressed(); }

void RadioButton::doLayout(Renderer& /*renderer*/) {
  const float touchSize = Style::controlHeightSm * m_scale;
  const float indicatorSize = (Style::fontSizeTitle + Style::spaceXs) * m_scale;
  const float indicatorInset = (touchSize - indicatorSize) * 0.5F;
  const float innerInset = (Style::spaceXs + Style::borderWidth) * m_scale;
  const float innerSize = indicatorSize - innerInset * 2.0F;

  setSize(touchSize, touchSize);

  if (m_outer != nullptr) {
    m_outer->setPosition(indicatorInset, indicatorInset);
    m_outer->setFrameSize(indicatorSize, indicatorSize);
    m_outer->setStyleRadius(indicatorSize * 0.5F);
  }

  if (m_inner != nullptr) {
    m_inner->setPosition(indicatorInset + innerInset, indicatorInset + innerInset);
    m_inner->setFrameSize(innerSize, innerSize);
    m_inner->setStyleRadius(innerSize * 0.5F);
  }

  if (m_inputArea != nullptr) {
    m_inputArea->setPosition(0.0F, 0.0F);
    m_inputArea->setFrameSize(width(), height());
  }
}

void RadioButton::applyState() {
  if (m_outer == nullptr || m_inner == nullptr) {
    return;
  }

  const auto paint = [this](ColorRole role) {
    const ColorSpec color = colorSpecFromRole(role);
    return m_enabled ? color : disabledColor(color, Style::disabledAlpha);
  };
  ColorSpec fill = paint(m_checked ? ColorRole::Primary : ColorRole::Surface);
  const ColorSpec border = paint(m_checked ? ColorRole::Primary : ColorRole::OutlineVariant);
  const bool focused = m_enabled && m_inputArea->focused() && InputDispatcher::keyboardModality();
  if (m_enabled) {
    fill = interactionFill(
        fill, interaction(hovered() || focused, pressed()), m_checked ? ColorRole::OnPrimary : ColorRole::OnSurface
    );
  }

  m_outer->setFill(fill);
  m_outer->setBorder(
      focused ? focusRingColorSpec() : border, (focused ? Style::focusRingWidth : Style::borderWidth) * m_scale
  );

  const ColorSpec innerFill = paint(m_checked ? ColorRole::OnPrimary : ColorRole::Surface);
  m_inner->setFill(innerFill);
  m_inner->setBorder(innerFill, 0.0F);
  m_inner->setVisible(m_checked);
}
