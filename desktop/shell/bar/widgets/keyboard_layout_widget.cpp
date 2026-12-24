#include "shell/bar/widgets/keyboard_layout_widget.h"

#include "dbus/tray/fcitx_status.h"
#include "dbus/tray/tray_service.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "shell/keyboard_layout_label.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "umbriel/desktop_state.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

  constexpr std::string_view kVerticalStableLabel = "WWW";

} // namespace

KeyboardLayoutWidget::KeyboardLayoutWidget(
    umbriel::DesktopState& platform, const TrayService* tray, Options options,
    std::unordered_map<std::string, std::string> customLabels
)
    : m_platform(platform), m_tray(tray), m_displayMode(options.display), m_showGlyph(options.showGlyph),
      m_showLabel(options.showLabel), m_hideWhenSingleLayout(options.hideWhenSingleLayout),
      m_customLabels(std::move(customLabels)), m_glyphName(std::move(options.glyph)),
      m_customImage(widget_custom_image::fromConfig(options.customImage, options.customImageColorize)),
      m_glyphPosition(options.glyphPosition) {
  if (m_glyphName.empty()) {
    m_glyphName = "keyboard";
  }
  setPeek(options.peek, options.peekDelayMs);
}

void KeyboardLayoutWidget::create() {
  auto area = ui::inputArea({});

  if (m_customImage.enabled()) {
    area->addChild(ui::image({.out = &m_image, .fit = ImageFit::Contain}));
  } else {
    area->addChild(
        ui::glyph({
            .out = &m_glyph,
            .glyph = m_glyphName,
            .glyphSize = Style::baseGlyphSize * m_contentScale,
            .color = widgetIconColorOr(colorSpecFromRole(ColorRole::OnSurface)),
        })
    );
  }

  area->addChild(
      ui::label({
          .out = &m_label,
          .text = "--",
          .font = labelFont().sized(Style::fontSizeBody * fontScale()),
      })
  );

  setRoot(std::move(area));
}

void KeyboardLayoutWidget::doLayout(Renderer& renderer, float containerWidth, float containerHeight) {
  if (m_label == nullptr || root() == nullptr) {
    return;
  }

  m_isVertical = containerHeight > containerWidth;
  sync(renderer);
  if (!root()->visible()) {
    root()->setSize(0.0F, 0.0F);
    return;
  }

  const bool showGlyph = m_showGlyph && (m_image != nullptr || m_glyph != nullptr);
  if (m_image != nullptr) {
    m_image->setVisible(m_showGlyph);
  }
  if (m_glyph != nullptr) {
    m_glyph->setVisible(m_showGlyph);
  }
  if (showGlyph) {
    if (m_image != nullptr) {
      widget_custom_image::sync(
          *m_image, renderer, m_customImage, m_contentScale, widgetIconColorOr(colorSpecFromRole(ColorRole::OnSurface))
      );
    } else {
      m_glyph->setGlyphSize(Style::baseGlyphSize * m_contentScale);
      m_glyph->setColor(widgetIconColorOr(colorSpecFromRole(ColorRole::OnSurface)));
      m_glyph->measure(renderer);
    }
    if (m_glyph != nullptr && m_glyph->width() <= 0.0F && m_glyphName == "keyboard") {
      // Some fonts may miss the keyboard glyph; use a guaranteed fallback.
      m_glyph->setGlyph("world");
      m_glyph->measure(renderer);
    }
  }

  m_label->setColor(widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)));
  m_label->setVisible(m_showLabel);
  m_label->setTextAlign(m_isVertical ? TextAlign::Center : TextAlign::Start);
  if (m_showLabel) {
    const float stableLabelWidth = std::round(renderer.measureText(kVerticalStableLabel, m_label->font()).width);
    m_label->setMinWidth(m_isVertical ? std::min(containerWidth, stableLabelWidth) : 0.0F);
    m_label->measure(renderer);
  }

  Node* icon = m_image != nullptr ? static_cast<Node*>(m_image) : static_cast<Node*>(m_glyph);
  layoutGlyphValue({
      .glyph = showGlyph ? icon : nullptr,
      .value = m_label,
      .glyphPosition = m_glyphPosition,
      .vertical = m_isVertical,
      .horizontalGap = Style::spaceXs,
  });
}

void KeyboardLayoutWidget::doUpdate(Renderer& renderer) { sync(renderer); }

std::optional<FcitxInputMethodState> KeyboardLayoutWidget::inputMethodState() const {
  if (m_tray == nullptr) {
    return std::nullopt;
  }
  return resolveFcitxInputMethodState(m_tray->items());
}

void KeyboardLayoutWidget::sync(Renderer& renderer) {
  if (m_label == nullptr) {
    return;
  }

  const auto inputMethod = inputMethodState();
  const auto& layout = m_platform.keyboardLayout();

  if (auto* node = root(); node != nullptr) {
    // An active fcitx input method is its own source of layouts, so the compositor's count does not apply.
    const bool shouldHide = m_hideWhenSingleLayout && !inputMethod.has_value() && layout && layout->names.size() == 1;
    node->setVisible(!shouldHide);
    if (shouldHide) {
      node->setSize(0.0F, 0.0F);
      requestRedraw();
      return;
    }
  }

  static const std::string empty;
  const auto& layoutName = inputMethod ? inputMethod->label : layout ? layout->currentName() : empty;
  std::string layoutLabel = inputMethod.has_value()
      ? resolveInputMethodLabel(layoutName, m_displayMode, m_customLabels)
      : resolveKeyboardLayoutLabel(layoutName, m_displayMode, m_customLabels);
  if (m_isVertical) {
    layoutLabel = StringUtils::truncateUtf8CodePoints(layoutLabel, 3);
  }

  if (layoutName == m_lastLayoutName && layoutLabel == m_lastLabel && m_isVertical == m_lastVertical) {
    return;
  }

  m_lastLayoutName = layoutName;
  m_lastLabel = layoutLabel;
  m_lastVertical = m_isVertical;

  if (m_image != nullptr) {
    m_image->setVisible(m_showGlyph);
  } else if (m_glyph != nullptr) {
    m_glyph->setVisible(m_showGlyph);
  }
  m_label->setVisible(m_showLabel);
  if (m_showLabel) {
    m_label->setFontSize(labelFontSize(m_isVertical));
    m_label->setText(layoutLabel);
    m_label->setColor(widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)));
    m_label->measure(renderer);
  }

  if (auto* area = static_cast<InputArea*>(root()); area != nullptr) {
    if (m_showLabel) {
      area->clearTooltip();
    } else {
      const std::string& tooltipText = layoutName.empty() ? layoutLabel : m_lastLayoutName;
      area->setTooltip(tooltipText);
    }
  }

  requestRedraw();
}
