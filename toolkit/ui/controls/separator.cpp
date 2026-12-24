#include "ui/controls/separator.h"

#include "render/core/render_math.h"
#include "render/core/render_styles.h"
#include "render/core/renderer.h"
#include "render/scene/rect_node.h"
#include "ui/controls/flex.h"

#include <algorithm>
#include <memory>

namespace {
  // Length of the fade at each end. Rules too short to keep a solid middle are drawn without it.
  constexpr float kEdgeFade = 48.0F;
} // namespace

Separator::Separator() {
  m_rectStart = static_cast<RectNode*>(addChild(std::make_unique<RectNode>()));
  m_rectEnd = static_cast<RectNode*>(addChild(std::make_unique<RectNode>()));
  m_paletteConn = paletteChanged().connect([this] { applyPalette(); });
  applyPalette();
}

void Separator::setColor(const ColorSpec& color) {
  m_color = color;
  applyPalette();
}

void Separator::setThickness(float thickness) {
  m_thickness = thickness;
  markLayoutDirty();
}

void Separator::setSpacing(float spacing) {
  if (m_spacing == spacing) {
    return;
  }
  m_spacing = spacing;
  markLayoutDirty();
}

void Separator::setOrientation(SeparatorOrientation orientation) {
  if (m_orientation == orientation) {
    return;
  }
  m_orientation = orientation;
  markLayoutDirty();
}

void Separator::setGradientEdges(bool enabled) {
  if (m_gradientEdges == enabled) {
    return;
  }
  m_gradientEdges = enabled;
  applyPalette();
}

bool Separator::ruleIsHorizontal() const {
  if (m_orientation == SeparatorOrientation::HorizontalRule) {
    return true;
  }
  if (m_orientation == SeparatorOrientation::VerticalRule) {
    return false;
  }
  if (const auto* flex = dynamic_cast<const Flex*>(parent()); flex != nullptr) {
    return flex->direction() == FlexDirection::Vertical;
  }
  return true;
}

// A fractional thickness would blur the rule and leave a gap before the next control.
float Separator::snappedThickness(const Renderer& renderer) const {
  const float scale = std::max(1.0F, renderer.renderScale());
  return std::max(1.0F / scale, snapToBufferPixel(m_thickness, scale));
}

void Separator::closeGap(Renderer& renderer, Node& left) const {
  const float target = x() - left.x();
  if (target > 0.0F && left.width() != target) {
    left.arrange(renderer, {.x = left.x(), .y = left.y(), .width = target, .height = left.height()});
  }
}

LayoutSize Separator::doMeasure(Renderer& renderer, const LayoutConstraints& constraints) {
  const bool horiz = ruleIsHorizontal();
  const float thickness = snappedThickness(renderer);
  float w = 0.0F;
  float h = 0.0F;
  if (horiz) {
    h = thickness + 2.0F * m_spacing;
    if (constraints.hasExactWidth()) {
      w = constraints.maxWidth;
    } else {
      w = width() > 0.0F ? width() : thickness;
    }
  } else {
    w = thickness + 2.0F * m_spacing;
    if (constraints.hasExactHeight()) {
      h = constraints.maxHeight;
    } else {
      h = height() > 0.0F ? height() : thickness;
    }
  }
  setSize(w, h);
  doLayout(renderer);
  return constraints.constrain(LayoutSize{w, h});
}

void Separator::doLayout(Renderer& renderer) {
  const float pixelScale = renderer.renderScale();
  const float thickness = snappedThickness(renderer);
  const bool horiz = ruleIsHorizontal();
  if (horiz) {
    const float w = width() > 0.0F ? width() : (parent() != nullptr ? parent()->width() : 0.0F);
    setSize(w, thickness + 2.0F * m_spacing);
    const float halfW = std::clamp(snapToBufferPixel(w * 0.5F, pixelScale), 0.0F, std::max(0.0F, w));
    m_rectStart->setPosition(0.0F, m_spacing);
    m_rectStart->setFrameSize(halfW, thickness);
    m_rectEnd->setPosition(halfW, m_spacing);
    m_rectEnd->setFrameSize(std::max(0.0F, w - halfW), thickness);
  } else {
    const float lineH = height() > 0.0F ? height() : (parent() != nullptr ? parent()->height() : 0.0F);
    setSize(thickness + 2.0F * m_spacing, lineH);
    const float halfH = std::clamp(snapToBufferPixel(lineH * 0.5F, pixelScale), 0.0F, std::max(0.0F, lineH));
    m_rectStart->setPosition(m_spacing, 0.0F);
    m_rectStart->setFrameSize(thickness, halfH);
    m_rectEnd->setPosition(m_spacing, halfH);
    m_rectEnd->setFrameSize(thickness, std::max(0.0F, lineH - halfH));
  }

  applyPalette();
}

void Separator::applyPalette() {
  const bool horiz = ruleIsHorizontal();

  const Color opaque = resolveColorSpec(m_color);
  const float half = (horiz ? width() : height()) * 0.5F;
  const bool fades = m_gradientEdges && half > kEdgeFade;
  const Color startEdge = fades ? Color{opaque.r, opaque.g, opaque.b, 0.0F} : opaque;
  const Color endEdge = startEdge;
  const GradientDirection dir = horiz ? GradientDirection::Horizontal : GradientDirection::Vertical;
  const float fade = fades ? kEdgeFade / half : 1.0F;

  m_rectStart->setStyle(
      RoundedRectStyle{
          .fill = startEdge,
          .border = clearColor(),
          .fillMode = FillMode::LinearGradient,
          .gradientDirection = dir,
          .gradientStops =
              {GradientStop{0.0F, startEdge}, GradientStop{0.0F, startEdge}, GradientStop{fade, opaque},
               GradientStop{1.0F, opaque}},
          .radius = 0.0F,
          .borderWidth = 0.0F,
      }
  );

  m_rectEnd->setStyle(
      RoundedRectStyle{
          .fill = opaque,
          .border = clearColor(),
          .fillMode = FillMode::LinearGradient,
          .gradientDirection = dir,
          .gradientStops =
              {GradientStop{0.0F, opaque}, GradientStop{1.0F - fade, opaque}, GradientStop{1.0F, endEdge},
               GradientStop{1.0F, endEdge}},
          .radius = 0.0F,
          .borderWidth = 0.0F,
      }
  );
}
