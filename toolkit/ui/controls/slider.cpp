#include "ui/controls/slider.h"

#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/core/render_styles.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/rect_node.h"
#include "render/text/glyph_registry.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/clamp.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>
#include <memory>
#include <utility>

namespace {

  constexpr double kValueEpsilon = 0.0001;

  RoundedRectStyle solidStyle(const Color& fill, const Radii& radius) {
    return RoundedRectStyle{
        .fill = fill,
        .border = fill,
        .fillMode = FillMode::Solid,
        .radius = radius,
        .borderWidth = 0.0F,
    };
  }

  Color resolved(ColorRole role) { return colorForRole(role); }

} // namespace

Slider::Slider() {
  auto track = std::make_unique<RectNode>();
  m_track = static_cast<RectNode*>(addChild(std::move(track)));

  m_fillClip = addChild(std::make_unique<Node>());
  auto fill = std::make_unique<RectNode>();
  m_fill = static_cast<RectNode*>(m_fillClip->addChild(std::move(fill)));

  auto thumb = std::make_unique<RectNode>();
  m_thumb = static_cast<RectNode*>(addChild(std::move(thumb)));

  auto area = std::make_unique<InputArea>();
  area->setOnEnter([this](const InputArea::PointerData& /*data*/) {
    applyVisualState();
    markPaintDirty();
  });
  area->setOnLeave([this] {
    applyVisualState();
    markPaintDirty();
  });
  area->setOnCancel([this] { applyVisualState(); });
  area->setOnPress([this](const InputArea::PointerData& data) {
    if (!m_enabled || data.button != BTN_LEFT) {
      return;
    }
    if (!data.pressed) {
      applyVisualState();
      markPaintDirty();
      if (m_onDragEnd) {
        m_onDragEnd();
      }
      return;
    }
    applyVisualState();
    updateFromLocalX(data.localX);
    markPaintDirty();
  });
  area->setOnMotion([this](const InputArea::PointerData& data) {
    if (!m_enabled || m_inputArea == nullptr || !m_inputArea->pressed()) {
      return;
    }
    updateFromLocalX(data.localX);
  });
  area->setOnAxisHandler([this](const InputArea::PointerData& data) {
    if (!m_enabled || !m_wheelAdjustEnabled || data.axis != WL_POINTER_AXIS_VERTICAL_SCROLL) {
      return false;
    }
    // Frame direction comes from the raw delta: detent-less streams (touchpads) quantize to a
    // whole step only every ~80 ms, and the frames between must stay owned by the slider or an
    // ancestor ScrollView scrolls the page while the wheel is still adjusting this slider.
    const float frameDelta = data.axisLines != 0.0F ? data.axisLines : static_cast<float>(data.axisValue);
    if (frameDelta == 0.0F) {
      return false;
    }
    // Per-line step: use the slider's snap step, else 5% of range.
    const double step = m_step > 0.0 ? m_step : (m_max - m_min) * 0.05;
    if (step <= 0.0) {
      return false;
    }
    // Wayland convention: positive frameDelta = scroll down. Scroll up should increase.
    const bool increase = frameDelta < 0.0F;
    if ((increase && m_value >= m_max - kValueEpsilon) || (!increase && m_value <= m_min + kValueEpsilon)) {
      return false;
    }
    const float steps = data.scrollSteps();
    if (steps != 0.0F) {
      setValue(m_value - steps * step);
      if (m_onDragEnd) {
        m_onDragEnd();
      }
    }
    return true;
  });
  area->setFocusable(true);
  area->setOnFocusGain([this] {
    applyVisualState();
    markPaintDirty();
  });
  area->setOnFocusLoss([this] {
    applyVisualState();
    markPaintDirty();
  });
  area->setOnKeyboardModalityChange([this] {
    applyVisualState();
    markPaintDirty();
  });
  area->setOnKeyDown([this](const InputArea::KeyData& key) {
    if (!key.pressed || !m_enabled) {
      return;
    }
    const double step = m_step > 0.0 ? m_step : (m_max - m_min) * 0.05;
    if (step <= 0.0) {
      return;
    }
    if (KeybindMatcher::matches(KeybindAction::Left, key.sym, key.modifiers)) {
      setValue(m_value + (Style::rtl() ? step : -step));
      if (m_onDragEnd) {
        m_onDragEnd();
      }
    } else if (KeybindMatcher::matches(KeybindAction::Right, key.sym, key.modifiers)) {
      setValue(m_value + (Style::rtl() ? -step : step));
      if (m_onDragEnd) {
        m_onDragEnd();
      }
    } else if (KeySymbol::isPageDown(key.sym)) {
      setValue(m_value - step * 10.0);
      if (m_onDragEnd) {
        m_onDragEnd();
      }
    } else if (KeySymbol::isPageUp(key.sym)) {
      setValue(m_value + step * 10.0);
      if (m_onDragEnd) {
        m_onDragEnd();
      }
    } else if (KeySymbol::isHome(key.sym)) {
      setValue(m_min);
      if (m_onDragEnd) {
        m_onDragEnd();
      }
    } else if (KeySymbol::isEnd(key.sym)) {
      setValue(m_max);
      if (m_onDragEnd) {
        m_onDragEnd();
      }
    }
  });
  m_inputArea = static_cast<InputArea*>(addChild(std::move(area)));
  m_inputArea->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
  m_roundingConn = Style::cornerRadiusChanged().connect([this] {
    if (m_filledScale) {
      updateGeometry();
    }
    applyVisualState();
  });

  applyVisualState();
}

void Slider::setRange(double minValue, double maxValue) {
  if (maxValue < minValue) {
    std::swap(minValue, maxValue);
  }
  if (m_min == minValue && m_max == maxValue) {
    return;
  }
  m_min = minValue;
  m_max = maxValue;
  const double next = snapped(m_value);
  const bool valueChanged = std::abs(next - m_value) >= kValueEpsilon;
  m_value = next;
  updateGeometry();
  markPaintDirty();
  if (valueChanged && m_onValueChanged) {
    m_onValueChanged(m_value);
  }
}

void Slider::setStep(double step) {
  m_step = std::max(step, 0.0);
  const double next = snapped(m_value);
  const bool valueChanged = std::abs(next - m_value) >= kValueEpsilon;
  m_value = next;
  updateGeometry();
  markPaintDirty();
  if (valueChanged && m_onValueChanged) {
    m_onValueChanged(m_value);
  }
}

void Slider::setValue(double value) {
  const double next = snapped(value);
  if (std::abs(next - m_value) < kValueEpsilon) {
    return;
  }
  m_value = next;
  updateGeometry();
  markPaintDirty();
  if (m_onValueChanged) {
    m_onValueChanged(m_value);
  }
}

void Slider::setEnabled(bool enabled) {
  if (m_enabled == enabled) {
    return;
  }
  m_enabled = enabled;
  applyVisualState();
  markPaintDirty();
}

void Slider::setTrackHeight(float height) {
  m_trackHeight = std::max(1.0F, height);
  updateGeometry();
  markLayoutDirty();
}

void Slider::setThumbSize(float size) {
  m_thumbSizePx = std::max(1.0F, size);
  updateGeometry();
  markLayoutDirty();
}

void Slider::setThumbGlyph(std::string_view name) {
  const char32_t glyph = name.empty() ? 0 : GlyphRegistry::lookup(name);
  if (m_filledScale || (!m_thumbGlyph && !glyph)) {
    return;
  }
  if (!m_thumbGlyph) {
    m_thumb->addChild(ui::glyph({.out = &m_thumbGlyph}));
    m_thumbGlyph->setHitTestVisible(false);
  }
  m_thumbGlyph->setVisible(glyph != 0);
  if (glyph) {
    m_thumbGlyph->setCodepoint(glyph);
  }
  applyVisualState();
  markLayoutDirty();
}

void Slider::setControlHeight(float height) {
  m_controlHeightPx = std::max(1.0F, height);
  updateGeometry();
  markLayoutDirty();
}

void Slider::setFilled(float scale) {
  setThumbGlyph({});
  m_filledScale = scale;
  m_fillClip->setClipChildren(true);
  m_inputArea->addChild(ui::glyph({.out = &m_glyph, .glyphSize = Style::baseGlyphSize * 1.25F * scale}));
  m_inputArea->addChild(
      ui::label(
          {.out = &m_label, .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::Medium}, .maxLines = 1}
      )
  );
  updateGeometry();
  applyVisualState();
  markLayoutDirty();
}

void Slider::setGlyph(std::string_view name) { m_glyph->setGlyph(name); }

void Slider::setText(std::string_view text) { m_label->setText(text); }

void Slider::setFillActive(bool active) {
  if (m_fillActive == active) {
    return;
  }
  m_fillActive = active;
  applyVisualState();
}

void Slider::setSurfaceOpacity(float opacity) {
  if (m_surfaceOpacity == opacity) {
    return;
  }
  m_surfaceOpacity = opacity;
  applyVisualState();
}

void Slider::setWheelAdjustEnabled(bool enabled) { m_wheelAdjustEnabled = enabled; }

void Slider::setOnValueChanged(std::function<void(double)> callback) { m_onValueChanged = std::move(callback); }

void Slider::setOnDragEnd(std::function<void()> callback) { m_onDragEnd = std::move(callback); }

bool Slider::dragging() const noexcept { return m_inputArea != nullptr && m_inputArea->pressed(); }

void Slider::doLayout(Renderer& renderer) {
  if (m_filledScale) {
    m_glyph->measure(renderer);
    m_label->measure(renderer);
  } else if (m_thumbGlyph && m_thumbGlyph->visible()) {
    m_thumbGlyph->setGlyphSize(m_thumbSizePx);
    m_thumbGlyph->setSize(m_thumbSizePx, m_thumbSizePx);
    m_thumbGlyph->measure(renderer);
    m_thumbGlyph->setPosition(
        (m_thumbSizePx - m_thumbGlyph->width()) * 0.5F, (m_thumbSizePx - m_thumbGlyph->height()) * 0.5F
    );
  }
  updateGeometry();
  applyVisualState();
}

LayoutSize Slider::doMeasure(Renderer& renderer, const LayoutConstraints& constraints) {
  return measureByLayout(renderer, constraints);
}

void Slider::doArrange(Renderer& renderer, const LayoutRect& rect) { arrangeByLayout(renderer, rect); }

void Slider::updateGeometry() {
  const float widthPx = width() > 0.0F ? width() : Style::sliderDefaultWidth;
  const float heightPx =
      m_filledScale ? m_controlHeightPx : std::max({m_thumbSizePx, m_trackHeight, m_controlHeightPx});
  setSize(widthPx, heightPx);

  const float trackHeight = m_filledScale ? heightPx : m_trackHeight;
  const float trackY = (heightPx - trackHeight) * 0.5F;
  const float trackX = trackInset();
  const float trackW = std::max(0.0F, widthPx - trackX * 2.0F);
  const float t = normalizedValue();
  const float tVis = Style::rtl() ? 1.0F - t : t;
  const float thumbX = trackX + tVis * trackW;
  const float thumbY = (heightPx - m_thumbSizePx) * 0.5F;

  m_track->setPosition(trackX, trackY);
  m_track->setFrameSize(trackW, trackHeight);

  const float fillX = Style::rtl() ? thumbX : trackX;
  const float fillWidth = std::max(0.0F, Style::rtl() ? trackX + trackW - thumbX : thumbX - trackX);
  m_fillClip->setPosition(fillX, trackY);
  m_fillClip->setFrameSize(fillWidth, trackHeight);

  if (m_filledScale) {
    // A fill narrower than its corners would not match the end of the track, so clip a wider one.
    const float rounded = std::max(fillWidth, 2.0F * Style::scaledRadiusLg(*m_filledScale));
    m_fill->setPosition(Style::rtl() ? fillWidth - rounded : 0.0F, 0.0F);
    m_fill->setFrameSize(rounded, trackHeight);
    // The thumb only draws the focus ring, above the fill.
    m_thumb->setPosition(trackX, trackY);
    m_thumb->setFrameSize(trackW, trackHeight);

    const auto place = [&](Node& node, float inset, bool atEnd) {
      node.setPosition(
          atEnd != Style::rtl() ? trackW - inset - node.width() : inset, (trackHeight - node.height()) * 0.5F
      );
    };
    place(*m_glyph, (trackHeight - m_glyph->width()) * 0.5F, false);
    place(*m_label, Style::spaceMd * *m_filledScale, true);
  } else {
    m_fill->setFrameSize(fillWidth, trackHeight);
    m_thumb->setPosition(
        util::clampOrdered(thumbX - m_thumbSizePx * 0.5F, trackX, trackX + trackW - m_thumbSizePx), thumbY
    );
    m_thumb->setFrameSize(m_thumbSizePx, m_thumbSizePx);
  }

  m_inputArea->setPosition(0.0F, 0.0F);
  m_inputArea->setFrameSize(widthPx, heightPx);
}

void Slider::updateFromLocalX(float x) {
  const float widthPx = width() > 0.0F ? width() : Style::sliderDefaultWidth;
  const float trackX = trackInset();
  const float trackW = std::max(0.0F, widthPx - trackX * 2.0F);
  if (trackW <= 0.0F) {
    return;
  }
  const double raw = static_cast<double>(std::clamp((x - trackX) / trackW, 0.0F, 1.0F));
  const double t = Style::rtl() ? 1.0 - raw : raw;
  setValue(m_min + t * (m_max - m_min));
}

void Slider::applyVisualState() {
  const bool hovering = m_inputArea != nullptr && m_inputArea->hovered();
  const bool pressing = m_inputArea != nullptr && m_inputArea->pressed();
  const bool focused = m_inputArea != nullptr && m_inputArea->focused() && InputDispatcher::keyboardModality();
  if (m_filledScale) {
    applyFilledState(interaction(hovering || focused, pressing), focused);
    return;
  }

  Color trackColor = resolved(ColorRole::OutlineVariant);
  Color fillColor = resolved(ColorRole::Primary);
  Color thumbColor = resolved(ColorRole::OnPrimary);
  Color thumbBorder = resolved(ColorRole::OutlineVariant);

  m_thumb->setVisible(m_enabled);

  if (!m_enabled) {
    trackColor =
        resolveColorSpec(disabledColor(colorSpecFromRole(ColorRole::OutlineVariant), Style::disabledOutlineAlpha));
    fillColor = resolveColorSpec(disabledColor(colorSpecFromRole(ColorRole::Primary), 0.5F));
  } else {
    thumbColor = resolveColorSpec(interactionFill(
        colorSpecFromRole(ColorRole::OnPrimary), interaction(hovering || focused, pressing), ColorRole::Primary
    ));
    if (focused) {
      thumbBorder = resolveColorSpec(focusRingColorSpec());
    }
  }

  auto trackStyle = solidStyle(trackColor, Style::scaledRadius(m_trackHeight * 0.5F));
  m_track->setStyle(trackStyle);

  auto fillStyle = solidStyle(fillColor, Style::scaledRadius(m_trackHeight * 0.5F));
  m_fill->setStyle(fillStyle);

  auto thumbStyle = solidStyle(thumbColor, Style::scaledRadius(m_thumbSizePx * 0.5F));
  thumbStyle.border = thumbBorder;
  thumbStyle.borderWidth = focused ? Style::focusRingWidth : Style::borderWidth;
  if (m_thumbGlyph && m_thumbGlyph->visible()) {
    thumbStyle.fill = clearColor();
    thumbStyle.borderWidth = focused ? Style::focusRingWidth : 0.0F;
    m_thumbGlyph->setColor(interactionFill(
        colorSpecFromRole(ColorRole::OnSurface), interaction(hovering || focused, pressing), ColorRole::Primary
    ));
  }
  m_thumb->setStyle(thumbStyle);
}

void Slider::applyFilledState(Interaction state, bool focused) {
  const float corner = Style::scaledRadiusLg(*m_filledScale);
  const Radii radius = Style::rtl() ? Radii{0, corner, corner, 0} : Radii{corner, 0, 0, corner};
  const auto surface = colorSpecFromRole(ColorRole::SurfaceContainerHigh);
  auto fill = interactionFill(surface, Interaction::Press);
  if (m_enabled && m_fillActive) {
    // Tint the track's own container, as a selected Button does.
    fill = selectionFill(state);
    fill.role = surface.role;
  }
  auto ink = colorSpecFromRole(ColorRole::OnSurface);
  if (!m_enabled) {
    ink = disabledColor(ink, Style::disabledAlpha);
  }
  m_glyph->setColor(ink);
  m_label->setColor(ink);
  m_track->setStyle(solidStyle(resolveColorSpec(scaleAlpha(surface, m_surfaceOpacity)), radius));
  m_fill->setStyle(solidStyle(resolveColorSpec(fill), radius));

  auto ring = solidStyle(clearColor(), radius);
  ring.border = resolveColorSpec(focusRingColorSpec());
  ring.borderWidth = Style::focusRingWidth;
  m_thumb->setStyle(ring);
  m_thumb->setVisible(m_enabled && focused);
}

float Slider::normalizedValue() const noexcept {
  if (m_max <= m_min) {
    return 0.0F;
  }
  return static_cast<float>(std::clamp((m_value - m_min) / (m_max - m_min), 0.0, 1.0));
}

double Slider::snapped(double value) const noexcept {
  const double clamped = std::clamp(value, m_min, m_max);
  if (m_step <= 0.0 || m_max <= m_min) {
    return clamped;
  }

  const double steps = std::round((clamped - m_min) / m_step);
  return std::clamp(m_min + steps * m_step, m_min, m_max);
}
