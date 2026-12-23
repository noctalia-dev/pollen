#include "ui/controls/input/password_mask.h"

#include "render/animation/animation.h"
#include "render/animation/animation_manager.h"
#include "render/core/color.h"
#include "render/core/renderer.h"
#include "render/scene/glyph_node.h"
#include "render/text/glyph_registry.h"
#include "ui/style.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>

namespace {

  PasswordMask::Variant g_variant = PasswordMask::Variant::CircleFilled;

  constexpr float kGlyphScale = 0.82F;

  char32_t codepointForIndex(std::size_t index) {
    if (g_variant == PasswordMask::Variant::CircleFilled) {
      return GlyphRegistry::lookup("circle-filled");
    }
    static const std::array<char32_t, 7> randomCodepoints = {
        GlyphRegistry::lookup("circle-filled"),        GlyphRegistry::lookup("pentagon-filled"),
        GlyphRegistry::lookup("michelin-star-filled"), GlyphRegistry::lookup("square-rounded-filled"),
        GlyphRegistry::lookup("guitar-pick-filled"),   GlyphRegistry::lookup("blob-filled"),
        GlyphRegistry::lookup("triangle-filled"),
    };
    return randomCodepoints[index % randomCodepoints.size()];
  }

  void layoutGlyph(
      Renderer& renderer, GlyphNode& glyph, char32_t codepoint, float glyphSize, float cellX, float cellSize,
      float inputHeight
  ) {
    glyph.setCodepoint(codepoint);
    glyph.setFontSize(glyphSize);
    glyph.setHitTestVisible(false);
    const auto metrics = renderer.measureGlyph(codepoint, glyphSize);
    // Shared horizontal em grid; per-glyph ink center on a common row line.
    const float cellCenterX = cellX + cellSize * 0.5F;
    const float emCenterX = glyphSize * 0.5F;
    const float inkCenterY = (metrics.top + metrics.bottom) * 0.5F;
    const float rowCenterY = inputHeight * 0.5F;
    glyph.setPosition(cellCenterX - emCenterX, rowCenterY - inkCenterY);
    // The node origin is the glyph baseline, so the ink center is the pivot animated scale/rotation must use.
    glyph.setTransformOrigin((metrics.left + metrics.right) * 0.5F, inkCenterY);
  }

} // namespace

void PasswordMask::setVariant(Variant variant) noexcept { g_variant = variant; }

float PasswordMask::cellWidth(float fontSize) { return std::round(fontSize * kGlyphScale); }

void PasswordMask::layout(Renderer& renderer, std::size_t count, float fontSize, float x, float height) {
  resize(count);
  const float cell = cellWidth(fontSize);
  for (std::size_t i = 0; i < m_glyphs.size(); ++i) {
    layoutGlyph(renderer, *m_glyphs[i], codepointForIndex(i), fontSize * kGlyphScale, x, cell, height);
    x += cell;
  }
}

void PasswordMask::setColor(const Color& color) {
  for (GlyphNode* glyph : m_glyphs) {
    glyph->setColor(color);
  }
}

void PasswordMask::resize(std::size_t count) {
  while (m_glyphs.size() > count) {
    m_parent.removeChild(m_glyphs.back());
    m_glyphs.pop_back();
  }
  while (m_glyphs.size() < count) {
    // Above the selection and the label, below the caret.
    auto* glyph = static_cast<GlyphNode*>(m_parent.insertChildAt(2, std::make_unique<GlyphNode>()));
    m_glyphs.push_back(glyph);
    animateIn(*glyph);
  }
}

void PasswordMask::animateIn(GlyphNode& glyph) {
  auto* animations = m_parent.animationManager();
  if (animations == nullptr) {
    return;
  }

  constexpr float kStartScale = 0.15F;
  // Fraction of the animation over which the glyph fades in.
  constexpr float kFadeInFraction = 0.35F;
  // Three alternating swings (right, left, right), starting and ending at zero rotation.
  constexpr float kWobbleSwings = 3.0F;
  constexpr float kWobbleAmplitude = 0.45F; // radians, ~26 degrees

  glyph.setOpacity(0.0F);
  glyph.setScale(kStartScale);
  glyph.setRotation(0.0F);

  auto* glyphPtr = &glyph;
  // Driven linearly so each animated property carries its own curve. The owner is the glyph node, so a
  // backspace that destroys it cancels this animation.
  animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animNormal), Easing::Linear,
      [glyphPtr](float t) {
        const float scaleEase = applyEasing(Easing::EaseOutCubic, t);
        glyphPtr->setScale(kStartScale + (1.0F - kStartScale) * scaleEase);
        glyphPtr->setOpacity(applyEasing(Easing::EaseOutCubic, std::min(1.0F, t / kFadeInFraction)));

        // Rotation stays on even for the rotationally symmetric circle mask: a non-zero rotation is what makes
        // the glyph renderer skip pixel snapping, which would otherwise jump the glyph a whole pixel per frame.
        const float wobbleDecay = applyEasing(Easing::EaseOutCubic, 1.0F - t);
        const float wobble = kWobbleAmplitude * std::sin(t * kWobbleSwings * std::numbers::pi_v<float>) * wobbleDecay;
        glyphPtr->setRotation(wobble);
      },
      [glyphPtr] {
        glyphPtr->setOpacity(1.0F);
        glyphPtr->setScale(1.0F);
        glyphPtr->setRotation(0.0F);
      },
      glyphPtr
  );
}
