#include "ui/controls/collapsible.h"

#include "core/input/keybind_matcher.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/node.h"
#include "ui/controls/glyph.h"
#include "ui/item_state.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

Collapsible::Collapsible() {
  setDirection(FlexDirection::Vertical);
  setAlign(FlexAlign::Stretch);

  auto area = std::make_unique<InputArea>();
  area->setFocusable(true);
  area->setOnClick([this](const InputArea::PointerData&) { toggleFromInput(); });
  area->setOnKeyDown([this](const InputArea::KeyData& key) {
    if (key.pressed && KeybindMatcher::matches(KeybindAction::Validate, key.sym, key.modifiers)) {
      toggleFromInput();
    }
  });
  area->setOnEnter([this](const InputArea::PointerData&) { refreshHeader(); });
  area->setOnPress([this](const auto&) { refreshHeader(); });
  area->setOnCancel([this] { refreshHeader(); });
  area->setOnLeave([this] { refreshHeader(); });
  area->setOnFocusGain([this] { refreshHeader(); });
  area->setOnFocusLoss([this] { refreshHeader(); });
  area->setOnKeyboardModalityChange([this] { refreshHeader(); });
  area->setEnabled(false);
  m_headerInput = static_cast<InputArea*>(addChild(std::move(area)));

  auto headerRow = std::make_unique<Flex>();
  headerRow->setDirection(FlexDirection::Horizontal);
  headerRow->setAlign(FlexAlign::Center);
  headerRow->setGap(Style::spaceXs);
  headerRow->setStyleRadius(Style::radiusMd);
  headerRow->setPadding(m_headerPaddingV, m_headerPaddingH);
  m_headerRow = static_cast<Flex*>(m_headerInput->addChild(std::move(headerRow)));

  auto chevron = std::make_unique<Glyph>();
  chevron->setGlyph("chevron-down");
  chevron->setGlyphSize(Style::fontSizeBody);
  chevron->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
  auto chevronButton = std::make_unique<Flex>();
  chevronButton->setAlign(FlexAlign::Center);
  chevronButton->setJustify(FlexJustify::Center);
  chevronButton->setStyleRadius(Style::radiusMd);
  chevronButton->setVisible(false);
  m_chevron = static_cast<Glyph*>(chevronButton->addChild(std::move(chevron)));
  m_chevronButton = static_cast<Flex*>(m_headerRow->addChild(std::move(chevronButton)));

  auto clip = std::make_unique<Node>();
  clip->setClipChildren(true);
  clip->setExcludeSubtreeFromTabOrder(true);
  m_clipContainer = addChild(std::move(clip));
  m_clipContainer->setParticipatesInLayout(false);
}

void Collapsible::toggleFromInput() {
  if (!m_headerInput->enabled()) {
    return;
  }
  setExpanded(!m_expanded);
  if (m_onToggle) {
    m_onToggle(m_expanded);
  }
}

void Collapsible::refreshHeader() {
  const ItemState state{
      .target = m_headerInput->focused() && InputDispatcher::keyboardModality(),
      .hovered = m_headerInput->hovered(),
      .pressed = m_headerInput->pressed(),
      .enabled = m_headerInput->enabled()
  };
  if (m_flushHeader) {
    const ItemPart chevron{m_chevron, ColorRole::OnSurfaceVariant};
    applyItemState(*m_chevronButton, state, {&chevron, 1}, {.scale = m_scale});
  } else {
    applyItemState(*m_headerRow, state);
  }
}

void Collapsible::setHeader(std::unique_ptr<Node> header, bool centered) {
  m_headerRow->setJustify(centered ? FlexJustify::Center : FlexJustify::Start);
  if (m_userHeader != nullptr) {
    m_headerRow->removeChild(m_userHeader);
    m_userHeader = nullptr;
  }
  if (header != nullptr) {
    header->setFlexGrow(centered ? 0.0F : 1.0F);
    m_userHeader = m_headerRow->insertChildAt(0, std::move(header));
  }
  markLayoutDirty();
}

void Collapsible::setSummary(std::unique_ptr<Node> summary) {
  if (m_summary) {
    removeChild(m_summary);
    m_summary = nullptr;
  }
  if (summary) {
    summary->setParticipatesInLayout(false);
    m_summary = insertChildAt(m_surface ? 2 : 1, std::move(summary));
  }
}

void Collapsible::setSurface(std::unique_ptr<Node> surface, float top) {
  if (m_surface) {
    removeChild(m_surface);
    m_surface = nullptr;
  }
  m_surfaceTop = top;
  if (surface) {
    surface->setParticipatesInLayout(false);
    m_surface = insertChildAt(0, std::move(surface));
  }
}

void Collapsible::setBody(std::unique_ptr<Node> body) {
  if (m_bodyNode != nullptr) {
    m_clipContainer->removeChild(m_bodyNode);
    m_bodyNode = nullptr;
  }
  if (body != nullptr) {
    m_bodyNode = m_clipContainer->addChild(std::move(body));
    m_bodyNode->setPosition(0.0F, 0.0F);
  }
  const bool hasBody = m_bodyNode != nullptr;
  m_chevronButton->setVisible(hasBody);
  if (m_headerInput != nullptr) {
    m_headerInput->setEnabled(hasBody);
  }
  m_bodyNaturalHeight = 0.0F;
  markLayoutDirty();
}

void Collapsible::setOnToggle(std::function<void(bool)> callback) { m_onToggle = std::move(callback); }

void Collapsible::setExpanded(bool expanded) {
  if (m_expanded == expanded) {
    return;
  }
  m_expanded = expanded;
  // Tab follows the requested state even while the body animates (collapsible_test).
  m_clipContainer->setExcludeSubtreeFromTabOrder(!expanded);

  if (auto* animations = animationManager()) {
    const float to = m_expanded ? 1.0F : 0.0F;
    if (m_animId != 0) {
      if (animations->retargetSpring(m_animId, to)) {
        return;
      }
      animations->cancel(m_animId);
    }
    m_animId = animations->animateSpring(
        {m_expandProgress}, to, kLayoutSpring, [this](float t) { applyExpandedProgress(t); }, [this] { m_animId = 0; },
        this
    );
    markPaintDirty();
  } else {
    applyExpandedProgress(m_expanded ? 1.0F : 0.0F);
  }
}

void Collapsible::setExpandedImmediate(bool expanded) {
  if (m_expanded == expanded && m_animId == 0) {
    return;
  }
  m_expanded = expanded;
  m_clipContainer->setExcludeSubtreeFromTabOrder(!expanded);
  if (m_animId != 0 && animationManager() != nullptr) {
    animationManager()->cancel(m_animId);
    m_animId = 0;
  }
  applyExpandedProgress(m_expanded ? 1.0F : 0.0F);
}

void Collapsible::setScale(float scale) {
  m_scale = std::max(0.1F, scale);
  if (m_chevron != nullptr) {
    m_chevron->setGlyphSize(Style::fontSizeBody * m_scale);
  }
  m_chevronButton->setStyleRadius(Style::radiusMd, m_scale);
  if (m_flushHeader) {
    m_chevronButton->setMinWidth(Style::controlHeightSm * m_scale);
    m_chevronButton->setMinHeight(Style::controlHeightSm * m_scale);
  }
  if (m_headerRow != nullptr) {
    m_headerRow->setGap(Style::spaceXs * m_scale);
    m_headerRow->setStyleRadius(Style::radiusMd, m_scale);
    m_headerRow->setPadding(m_headerPaddingV * m_scale, m_headerPaddingH * m_scale);
  }
  markLayoutDirty();
}

void Collapsible::setHeaderPadding(float vertical, float horizontal) {
  m_headerPaddingV = vertical;
  m_headerPaddingH = horizontal;
  if (m_headerRow != nullptr) {
    m_headerRow->setPadding(m_headerPaddingV * m_scale, m_headerPaddingH * m_scale);
  }
  markLayoutDirty();
}

void Collapsible::setFlushHeader() {
  m_flushHeader = true;
  setHeaderPadding(0.0F, 0.0F);
  setScale(m_scale);
}

void Collapsible::applyExpandedProgress(float t) {
  m_expandProgress = t;

  if (m_chevron != nullptr) {
    m_chevron->setRotation(t * std::numbers::pi_v<float>);
  }

  m_clipHeight = t * m_bodyNaturalHeight;
  if (m_clipContainer != nullptr) {
    m_clipContainer->setFrameSize(m_clipContainer->width(), m_clipHeight);
  }

  markLayoutDirty();
}

void Collapsible::doLayout(Renderer& renderer) {
  Flex::doLayout(renderer);

  LayoutConstraints bodyConstraints;
  if (width() > 0.0F) {
    bodyConstraints.setExactWidth(width());
  }
  if (m_bodyNode != nullptr) {
    LayoutSize bodySz = m_bodyNode->measure(renderer, bodyConstraints);
    if (std::abs(bodySz.height - m_bodyNaturalHeight) > 0.5F) {
      m_bodyNaturalHeight = bodySz.height;
      if (m_animId == 0) {
        m_clipHeight = m_expanded ? m_bodyNaturalHeight : 0.0F;
      }
    }
  }

  if (m_headerInput != nullptr && m_headerRow != nullptr) {
    m_headerInput->setFrameSize(width(), m_headerRow->height());
    m_headerRow->arrange(renderer, LayoutRect{0.0F, 0.0F, width(), m_headerRow->height()});
  }

  float bodyTop = m_headerInput->height();
  if (m_summary) {
    const float summaryH = m_summary->measure(renderer, bodyConstraints).height;
    m_summary->arrange(renderer, {0.0F, bodyTop, width(), summaryH});
    bodyTop += summaryH;
  }

  if (m_clipContainer != nullptr) {
    m_clipContainer->setFrameSize(width(), m_clipHeight);
    m_clipContainer->setPosition(0.0F, bodyTop);
    if (m_bodyNode != nullptr && m_bodyNaturalHeight > 0.0F) {
      m_bodyNode->arrange(renderer, LayoutRect{0.0F, 0.0F, width(), m_bodyNaturalHeight});
    }
  }

  if (m_surface) {
    const float top = m_headerInput->height() + m_surfaceTop;
    m_surface->arrange(renderer, {0.0F, top, width(), std::max(0.0F, bodyTop + m_clipHeight - top)});
  }

  setFrameSize(width(), bodyTop + m_clipHeight);
}

LayoutSize Collapsible::doMeasure(Renderer& renderer, const LayoutConstraints& constraints) {
  LayoutSize headerSize;
  if (m_headerRow != nullptr) {
    headerSize = m_headerRow->measure(renderer, constraints);
    if (m_headerInput != nullptr) {
      m_headerInput->setFrameSize(headerSize.width, headerSize.height);
    }
  }

  LayoutConstraints bodyConstraints;
  if (constraints.hasMaxWidth) {
    bodyConstraints.setExactWidth(constraints.maxWidth);
  }
  if (m_summary) {
    const auto summary = m_summary->measure(renderer, bodyConstraints);
    headerSize.width = std::max(headerSize.width, summary.width);
    headerSize.height += summary.height;
  }
  if (m_bodyNode != nullptr) {
    LayoutSize bodySz = m_bodyNode->measure(renderer, bodyConstraints);
    m_bodyNaturalHeight = bodySz.height;
    m_clipHeight = m_expandProgress * m_bodyNaturalHeight;
  }

  return constraints.constrain(LayoutSize{headerSize.width, headerSize.height + m_clipHeight});
}

void Collapsible::doArrange(Renderer& renderer, const LayoutRect& rect) {
  setPosition(rect.x, rect.y);
  setFrameSize(rect.width, rect.height);
  doLayout(renderer);
}
