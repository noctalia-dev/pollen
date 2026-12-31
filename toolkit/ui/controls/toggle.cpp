#include "ui/controls/toggle.h"

#include "core/input/keybind_matcher.h"
#include "render/animation/animation_manager.h"
#include "render/core/color.h"
#include "render/core/render_styles.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/rect_node.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <memory>

Toggle::Toggle() {
  setAlign(FlexAlign::Center);
  setDirection(FlexDirection::Horizontal);
  setMirrorInRtl(false);
  setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);

  auto thumb = std::make_unique<RectNode>();
  m_thumb = static_cast<RectNode*>(addChild(std::move(thumb)));

  auto area = std::make_unique<InputArea>();
  area->setOnEnter([this](const InputArea::PointerData& /*data*/) { applyState(); });
  area->setOnCancel([this] { applyState(); });
  area->setOnLeave([this] { applyState(); });
  area->setOnPress([this](const InputArea::PointerData& /*data*/) { applyState(); });
  area->setOnClick([this](const InputArea::PointerData& /*data*/) {
    if (!m_enabled) {
      return;
    }
    activateFromInput();
  });
  area->setFocusable(true);
  area->setOnFocusGain([this] { applyState(); });
  area->setOnFocusLoss([this] { applyState(); });
  area->setOnKeyboardModalityChange([this] { applyState(); });
  area->setOnKeyDown([this](const InputArea::KeyData& key) {
    if (!key.pressed || !m_enabled) {
      return;
    }
    if (KeybindMatcher::matches(KeybindAction::Validate, key.sym, key.modifiers)) {
      activateFromInput();
    }
  });
  m_inputArea = static_cast<InputArea*>(addChild(std::move(area)));
  m_inputArea->setParticipatesInLayout(false);
  m_inputArea->setZIndex(1);

  applySize();
  applyState();
  m_paletteConn = paletteChanged().connect([this] { applyAnimatedState(m_animationProgress); });
  m_roundingConn = Style::cornerRadiusChanged().connect([this] { applyAnimatedState(m_animationProgress); });
}

void Toggle::setChecked(bool checked) {
  if (m_checked == checked) {
    return;
  }
  m_checked = checked;

  if (auto* animations = animationManager()) {
    const float to = m_checked ? 1.0F : 0.0F;
    if (m_animId != 0) {
      if (animations->retargetSpring(m_animId, to)) {
        return;
      }
      animations->cancel(m_animId);
    }
    m_animId = animations->animateSpring(
        {m_animationProgress}, to, kControlSpring, [this](float t) { applyAnimatedState(t); }, [this] { m_animId = 0; },
        this
    );
    // Mark dirty so the surface's frame loop restarts and ticks the animation
    markPaintDirty();
  } else {
    applyState();
  }
}

void Toggle::setCheckedImmediate(bool checked) {
  if (m_checked == checked && m_animId == 0) {
    return;
  }
  m_checked = checked;
  if (m_animId != 0 && animationManager() != nullptr) {
    animationManager()->cancel(m_animId);
    m_animId = 0;
  }
  applyState();
}

void Toggle::setEnabled(bool enabled) {
  if (m_enabled == enabled) {
    return;
  }
  m_enabled = enabled;
  if (m_inputArea != nullptr) {
    m_inputArea->setEnabled(enabled);
  }
  applyState();
}

void Toggle::setToggleSize(ToggleSize size) {
  if (m_size == size) {
    return;
  }
  m_size = size;
  applySize();
  applyState();
}

void Toggle::setScale(float scale) {
  m_scale = std::max(0.1F, scale);
  applySize();
  applyState();
  markLayoutDirty();
}

void Toggle::setOnChange(std::function<void(bool)> callback) { m_onChange = std::move(callback); }

void Toggle::setTabFocusKey(std::string key) {
  if (m_inputArea != nullptr) {
    m_inputArea->setTabFocusKey(std::move(key));
  }
}

void Toggle::activateFromInput() {
  const bool next = !m_checked;
  setChecked(next);
  if (m_onChange) {
    m_onChange(next);
  }
}

bool Toggle::hovered() const noexcept { return m_inputArea != nullptr && m_inputArea->hovered(); }

bool Toggle::pressed() const noexcept { return m_inputArea != nullptr && m_inputArea->pressed(); }

void Toggle::doLayout(Renderer& renderer) {
  Flex::doLayout(renderer);

  if (m_inputArea != nullptr) {
    m_inputArea->setPosition(0.0F, 0.0F);
    m_inputArea->setFrameSize(width(), height());
  }
}

LayoutSize Toggle::doMeasure(Renderer& renderer, const LayoutConstraints& constraints) {
  return measureByLayout(renderer, constraints);
}

void Toggle::doArrange(Renderer& renderer, const LayoutRect& rect) { arrangeByLayout(renderer, rect); }

void Toggle::applySize() {
  switch (m_size) {
  case ToggleSize::Small:
    m_thumbSize = Style::toggleThumbSizeSm * m_scale;
    m_inset = Style::toggleInsetSm * m_scale;
    m_travel = Style::toggleTravelSm * m_scale;
    break;
  case ToggleSize::Medium:
    m_thumbSize = Style::toggleThumbSizeMd * m_scale;
    m_inset = Style::toggleInsetMd * m_scale;
    m_travel = Style::toggleTravelMd * m_scale;
    break;
  case ToggleSize::Large:
    m_thumbSize = Style::toggleThumbSizeLg * m_scale;
    m_inset = Style::toggleInsetLg * m_scale;
    m_travel = Style::toggleTravelLg * m_scale;
    break;
  }

  m_thumb->setFrameSize(m_thumbSize, m_thumbSize);
  setStyleRadius((m_thumbSize + (m_inset * 2.0F)) * 0.5F);
}

void Toggle::applyState() { applyAnimatedState(m_animId != 0 ? m_animationProgress : (m_checked ? 1.0F : 0.0F)); }

void Toggle::applyAnimatedState(float t) {
  m_animationProgress = t;
  const bool focused = m_enabled && m_inputArea->focused() && InputDispatcher::keyboardModality();
  const auto phase = m_enabled ? interaction(hovered() || focused, pressed()) : Interaction::Rest;
  const auto track = [&](ColorRole role, ColorRole ink) {
    const ColorSpec rest = colorSpecFromRole(role);
    return resolveColorSpec(m_enabled ? interactionFill(rest, phase, ink) : disabledColor(rest, Style::disabledAlpha));
  };
  const Color trackColor = lerpColor(
      track(ColorRole::OutlineVariant, ColorRole::OnSurface), track(ColorRole::Primary, ColorRole::OnPrimary), t
  );
  // Hollow when disabled: a faded off track alone reads as a regular off track.
  const Color thumbColor = m_enabled ? track(ColorRole::OnPrimary, ColorRole::OnPrimary) : trackColor;
  const float thumbX = m_inset + m_travel * (Style::rtl() ? 1.0F - t : t);
  setFill(m_enabled ? trackColor : clearColor());
  setBorder(
      focused ? focusRingColorSpec() : fixedColorSpec(trackColor),
      (focused ? Style::focusRingWidth : Style::borderWidth) * m_scale
  );
  m_thumb->setPosition(thumbX, m_inset);

  auto thumbStyle = m_thumb->style();
  thumbStyle.fillMode = FillMode::Solid;
  thumbStyle.radius = Style::scaledRadius(m_thumbSize * 0.5F);
  thumbStyle.borderWidth = 0.0F;
  thumbStyle.fill = thumbColor;
  m_thumb->setStyle(thumbStyle);

  // Padding keeps Flex size consistent regardless of thumb position
  const float rightPad = m_inset + m_travel - (thumbX - m_inset);
  setPadding(m_inset, rightPad, m_inset, thumbX);
}
