#include "shell/bar/widgets/sysmon/widget.h"

#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "system/system_monitor_service.h"
#include "ui/builders.h"
#include "ui/controls/flex.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

using namespace shell::sysmon;

namespace {

  // The gauge track is a dimmed version of the gauge fill so it inherits the
  // fill's readability against whatever sits behind it (e.g. a custom background).
  ColorSpec gaugeTrackColor(const ColorSpec& fill) {
    ColorSpec track = fill;
    track.alpha *= 0.3F;
    return track;
  }

  constexpr auto kSamplePublishSlack = std::chrono::milliseconds(20);
  constexpr auto kSampleRetryDelay = std::chrono::milliseconds(25);
  constexpr auto kInitialSampleRetryDelay = std::chrono::milliseconds(250);

} // namespace

SysmonWidget::SysmonWidget(SystemMonitorService* monitor, ConfigService& configService, SysmonWidgetOptions options)
    : m_options(std::move(options)), m_readings(monitor, configService, m_options),
      m_graph(m_readings, [this] { requestRedraw(); }),
      m_customImage(widget_custom_image::fromConfig(m_options.customImage, m_options.customImageColorize)) {
  setPeek(m_options.peek, m_options.peekDelayMs);
}

void SysmonWidget::create() {
  // The shared `custom_label` is rendered inside the identity group below; keep the base
  // wrapper from adding a second copy for this widget.
  markCustomLabelHandled();

  auto container = ui::inputArea({});

  std::unique_ptr<Node> iconNode;
  if (m_options.showGlyph && m_customImage.enabled()) {
    iconNode = ui::image({.out = &m_image, .fit = ImageFit::Contain});
  } else if (m_options.showGlyph) {
    iconNode = ui::glyph({
        .out = &m_glyph,
        .glyph = m_options.glyph.empty() ? statGlyph(m_options.stat) : m_options.glyph,
        .glyphSize = Style::baseGlyphSize * m_contentScale,
        .color = widgetIconColorOr(colorSpecFromRole(ColorRole::OnSurface)),
    });
  }

  std::unique_ptr<Node> customLabelNode;
  if (!m_options.customLabel.empty()) {
    customLabelNode = ui::label({
        .out = &m_customLabel,
        .text = m_options.customLabel,
        .font = labelFont().sized(Style::fontSizeBody * fontScale()),
        .color = widgetIconColorOr(colorSpecFromRole(ColorRole::OnSurface)),
    });
  }

  std::unique_ptr<Node> identityNode;
  if (iconNode != nullptr || customLabelNode != nullptr) {
    auto identityGroup = ui::box({.fill = clearColorSpec()});
    m_identityGroup = static_cast<Box*>(identityGroup.get());
    if (iconNode != nullptr) {
      m_identityGroup->addChild(std::move(iconNode));
    }
    if (customLabelNode != nullptr) {
      m_identityGroup->addChild(std::move(customLabelNode));
    }
    identityNode = std::move(identityGroup);
  }

  std::unique_ptr<Node> graphOrGaugeNode;
  if (m_options.visualization == SysmonVisualization::Graph) {
    graphOrGaugeNode = m_graph.create(m_contentScale);
  } else if (m_options.splitsCores()) {
    graphOrGaugeNode = m_coreGauges.create(m_contentScale);
  } else if (m_options.visualization == SysmonVisualization::Gauge) {
    const ColorSpec base = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface));
    graphOrGaugeNode = ui::progressBar({
        .fill = base,
        .track = gaugeTrackColor(base),
        .progress = 0.0F,
    });
    m_gauge = static_cast<ProgressBar*>(graphOrGaugeNode.get());
  }

  std::unique_ptr<Node> textNode;
  if (m_options.showValue) {
    textNode = ui::label({
        .out = &m_label,
        .font = labelFont().sized(Style::fontSizeBody * fontScale()),
        .minWidth = m_options.labelMinWidth > 0
            ? std::optional<float>{static_cast<float>(m_options.labelMinWidth) * m_contentScale}
            : std::optional<float>{},
    });
  }

  m_containerRow = static_cast<Flex*>(container->addChild(ui::row({.gap = Style::spaceXs * m_contentScale})));
  if (m_options.glyphPosition == GlyphPosition::Before) {
    if (identityNode != nullptr) {
      m_containerRow->addChild(std::move(identityNode));
    }
    if (graphOrGaugeNode != nullptr) {
      m_containerRow->addChild(std::move(graphOrGaugeNode));
    }
    if (textNode != nullptr) {
      m_containerRow->addChild(std::move(textNode));
    }
  } else {
    if (textNode != nullptr) {
      m_containerRow->addChild(std::move(textNode));
    }
    if (graphOrGaugeNode != nullptr) {
      m_containerRow->addChild(std::move(graphOrGaugeNode));
    }
    if (identityNode != nullptr) {
      m_containerRow->addChild(std::move(identityNode));
    }
  }

  setRoot(std::move(container));

  syncVisualPalette();
  m_paletteConn = paletteChanged().connect([this] {
    syncVisualPalette();
    requestRedraw();
  });
}

void SysmonWidget::syncVisualPalette() {
  const ColorSpec track = gaugeTrackColor(widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)));
  if (m_options.visualization == SysmonVisualization::Graph) {
    m_graph.syncBackground();
  }
  if (m_gauge != nullptr) {
    m_gauge->setTrack(track);
  }
  syncCoreGaugeColors();
  syncValueColor();
}

void SysmonWidget::syncCoreGaugeColors() {
  const ColorSpec base = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface));
  m_coreGauges.setColors(gaugeTrackColor(base), [&](double usage) { return currentValueColor(base, usage); });
}

void SysmonWidget::syncValueColor() {
  const Color valueColor = currentValueColor(widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)));
  const Color iconColor = m_widgetIconColor.has_value() ? resolveColorSpec(m_widgetIconColor.value()) : valueColor;
  if (m_glyph != nullptr) {
    m_glyph->setColor(iconColor);
  }
  if (m_image != nullptr) {
    widget_custom_image::syncTint(*m_image, m_customImage, fixedColorSpec(iconColor));
  }
  if (m_customLabel != nullptr) {
    m_customLabel->setColor(iconColor);
  }
  if (m_label != nullptr) {
    m_label->setColor(valueColor);
  }
  if (m_options.visualization == SysmonVisualization::Graph) {
    m_graph.setColor(valueColor);
  }
  if (m_gauge != nullptr) {
    m_gauge->setFill(valueColor);
  }
}

Color SysmonWidget::currentValueColor(ColorSpec baseColor, std::optional<double> value) {
  const Color base = resolveColorSpec(baseColor);
  const Color highlight = resolveColorSpec(m_options.highlightColor);
  const auto factor = static_cast<float>(value ? m_readings.highlight(*value) : m_readings.highlight());
  return lerpHsvChromaWeighted(base, highlight, factor);
}

void SysmonWidget::syncIdentity(Renderer& renderer) {
  const Color valueColor = currentValueColor(widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)));
  const Color iconColor = m_widgetIconColor.has_value() ? resolveColorSpec(m_widgetIconColor.value()) : valueColor;
  if (m_image != nullptr) {
    widget_custom_image::sync(*m_image, renderer, m_customImage, m_contentScale, fixedColorSpec(iconColor));
  }
  if (m_glyph != nullptr) {
    m_glyph->setGlyphSize(Style::baseGlyphSize * m_contentScale);
    m_glyph->measure(renderer);
  }
  if (m_customLabel != nullptr) {
    m_customLabel->setFontSize(labelFontSize(m_isVerticalBar));
    m_customLabel->measure(renderer);
  }
}

float SysmonWidget::iconWidth() const {
  if (m_image != nullptr) {
    return m_image->width();
  }
  return m_glyph != nullptr ? m_glyph->width() : 0.0F;
}

float SysmonWidget::iconHeight() const {
  if (m_image != nullptr) {
    return m_image->height();
  }
  return m_glyph != nullptr ? m_glyph->height() : 0.0F;
}

void SysmonWidget::setIconPosition(float x, float y) {
  if (m_image != nullptr) {
    m_image->setPosition(x, y);
  } else if (m_glyph != nullptr) {
    m_glyph->setPosition(x, y);
  }
}

LayoutSize SysmonWidget::layoutIdentityGroup(float gap) {
  if (m_identityGroup == nullptr) {
    return {};
  }

  const float iconW = iconWidth();
  const float iconH = iconHeight();
  const float customLabelW = m_customLabel != nullptr ? m_customLabel->width() : 0.0F;
  const float customLabelH = m_customLabel != nullptr ? m_customLabel->height() : 0.0F;
  const bool hasIcon = m_glyph != nullptr || m_image != nullptr;
  const bool hasCustomLabel = m_customLabel != nullptr;
  const float identityGap = hasIcon && hasCustomLabel ? gap : 0.0F;
  const bool iconFirst = m_options.glyphPosition == GlyphPosition::Before;

  LayoutSize size;
  if (m_isVerticalBar) {
    size.width = std::max(iconW, customLabelW);
    size.height = iconH + identityGap + customLabelH;
    const float iconY = iconFirst ? 0.0F : customLabelH + identityGap;
    const float customLabelY = iconFirst ? iconH + identityGap : 0.0F;
    setIconPosition((size.width - iconW) * 0.5F, iconY);
    if (m_customLabel != nullptr) {
      m_customLabel->setPosition((size.width - customLabelW) * 0.5F, customLabelY);
    }
  } else {
    size.width = iconW + identityGap + customLabelW;
    size.height = std::max(iconH, customLabelH);
    const float iconX = iconFirst ? 0.0F : customLabelW + identityGap;
    const float customLabelX = iconFirst ? iconW + identityGap : 0.0F;
    setIconPosition(iconX, (size.height - iconH) * 0.5F);
    if (m_customLabel != nullptr) {
      m_customLabel->setPosition(customLabelX, (size.height - customLabelH) * 0.5F);
    }
  }
  m_identityGroup->setSize(size.width, size.height);
  return size;
}

bool SysmonWidget::syncLabelText(const std::string& raw) {
  if (m_label == nullptr) {
    return false;
  }

  if (raw == m_lastRawValue && m_isVerticalBar == m_lastLabelVertical) {
    return false;
  }

  m_lastRawValue = raw;
  m_lastLabelVertical = m_isVerticalBar;
  m_label->setText(displayText(raw, m_options.showUnits));
  requestRedraw();
  return true;
}

void SysmonWidget::syncGaugeProgress(double normalized) {
  if (m_gauge == nullptr) {
    return;
  }

  const float fillAxis = m_isVerticalBar ? m_gauge->width() : m_gauge->height();
  const float progress = (fillAxis > 0.0F && normalized * fillAxis < 1.0F) ? 0.0F : static_cast<float>(normalized);
  m_gauge->setProgress(progress);
  requestRedraw();
}

void SysmonWidget::updateCoreGauges() {
  if (!m_readings.running()) {
    m_coreGauges.clearUsage();
    return;
  }

  // Per-core ticks never advance sampledAt, so split gauges self-schedule on the sampler's own
  // fixed cadence rather than the history-driven timing the graph uses.
  m_updateTimer.start(SystemMonitorService::kCpuCoreInterval, [this] { requestUpdate(); });

  auto usage = m_readings.coreUsage();
  if (usage.empty()) {
    return;
  }
  m_coreGauges.setUsage(std::move(usage));
  syncCoreGaugeColors();
  requestRedraw();
}

void SysmonWidget::doLayout(Renderer& renderer, float containerWidth, float containerHeight) {
  const bool isVerticalBar = containerHeight > containerWidth;
  const bool orientationChanged = m_isVerticalBar != isVerticalBar;
  m_isVerticalBar = isVerticalBar;
  m_containerRow->setDirection(isVerticalBar ? FlexDirection::Vertical : FlexDirection::Horizontal);

  syncVisualPalette();
  syncIdentity(renderer);

  const float gap = Style::spaceXs * m_contentScale;
  const LayoutSize identitySize = layoutIdentityGroup(gap);
  const bool hasIdentity = m_identityGroup != nullptr;
  const float baseSize = Style::fontSizeBody * m_contentScale;

  if (m_label != nullptr) {
    // TextAlign is logical (End is the left edge in RTL); keep values physically right-aligned in both directions.
    const TextAlign rightAlign = Style::rtl() ? TextAlign::Start : TextAlign::End;
    m_label->setTextAlign(isVerticalBar ? TextAlign::Center : rightAlign);
    if (orientationChanged || m_lastRawValue.empty()) {
      syncLabelText(m_lastRawValue.empty() ? m_readings.text() : m_lastRawValue);
    }
    m_label->setFontSize(labelFontSize(isVerticalBar));
    m_label->measure(renderer);
  }
  const float labelW = m_label != nullptr ? m_label->width() : 0.0F;
  const float labelH = m_label != nullptr ? m_label->height() : 0.0F;

  Node* visualizationNode = nullptr;
  float visualizationW = 0.0F;
  float visualizationH = 0.0F;
  const float gaugeStem = hasIdentity ? std::round(baseSize * 0.85F) : std::round(baseSize * 1.2F);
  if (m_options.splitsCores()) {
    if (!m_coreGauges.empty()) {
      const float depth = isVerticalBar ? std::max(identitySize.width, gaugeStem) : gaugeStem;
      const float extent = m_coreGauges.layout(m_contentScale, depth, isVerticalBar);
      visualizationW = isVerticalBar ? depth : extent;
      visualizationH = isVerticalBar ? extent : depth;
      visualizationNode = m_coreGauges.node();
    }
  } else if (m_gauge != nullptr) {
    const float gaugeThickness = std::max(3.0F, roundf(baseSize * 0.3F));
    if (isVerticalBar) {
      visualizationW = std::max(identitySize.width, gaugeStem);
      visualizationH = gaugeThickness;
      m_gauge->setOrientation(ProgressBarOrientation::Horizontal);
      m_gauge->setStyleRadius(visualizationH / 2.0F);
    } else {
      visualizationW = gaugeThickness;
      visualizationH = gaugeStem;
      m_gauge->setOrientation(ProgressBarOrientation::Vertical);
      m_gauge->setStyleRadius(visualizationW / 2.0F);
    }
    m_gauge->setSize(visualizationW, visualizationH);
    visualizationNode = m_gauge;
  } else if (m_options.visualization == SysmonVisualization::Graph) {
    visualizationW =
        isVerticalBar ? std::min(50.0F * m_contentScale, std::max(1.0F, containerWidth)) : 50.0F * m_contentScale;
    visualizationH = hasIdentity ? identitySize.height : std::round(baseSize * 1.2F);
    m_graph.setSize(visualizationW, visualizationH);
    visualizationNode = m_graph.node();
  }

  float cursor = 0.0F;
  bool hasPrevious = false;
  const auto nextPosition = [&](float extent) {
    if (hasPrevious) {
      cursor += gap;
    }
    const float position = cursor;
    cursor += extent;
    hasPrevious = true;
    return position;
  };

  if (isVerticalBar) {
    const float contentW = std::max({identitySize.width, visualizationW, labelW});
    const auto placeIdentity = [&] {
      if (!hasIdentity) {
        return;
      }
      const float y = nextPosition(identitySize.height);
      m_identityGroup->setPosition((contentW - identitySize.width) * 0.5F, y);
    };
    const auto placeVisualization = [&] {
      if (visualizationNode == nullptr) {
        return;
      }
      const float y = nextPosition(visualizationH);
      visualizationNode->setPosition(std::round((contentW - visualizationW) * 0.5F), y);
    };
    const auto placeValue = [&] {
      if (m_label == nullptr) {
        return;
      }
      const float y = nextPosition(labelH);
      m_label->setPosition((contentW - labelW) * 0.5F, y);
    };
    if (m_options.glyphPosition == GlyphPosition::Before) {
      placeIdentity();
      placeVisualization();
      placeValue();
    } else {
      placeValue();
      placeVisualization();
      placeIdentity();
    }
    m_containerRow->setSize(contentW, cursor);
    root()->setSize(contentW, cursor);
  } else {
    const float contentH = std::max({identitySize.height, visualizationH, labelH});
    const auto placeIdentity = [&] {
      if (!hasIdentity) {
        return;
      }
      const float x = nextPosition(identitySize.width);
      m_identityGroup->setPosition(x, (contentH - identitySize.height) * 0.5F);
    };
    const auto placeVisualization = [&] {
      if (visualizationNode == nullptr) {
        return;
      }
      const float x = nextPosition(visualizationW);
      visualizationNode->setPosition(x, std::round((contentH - visualizationH) * 0.5F));
    };
    const auto placeValue = [&] {
      if (m_label == nullptr) {
        return;
      }
      const float x = nextPosition(labelW);
      m_label->setPosition(x, (contentH - labelH) * 0.5F);
    };
    if (m_options.glyphPosition == GlyphPosition::Before) {
      placeIdentity();
      placeVisualization();
      placeValue();
    } else {
      placeValue();
      placeVisualization();
      placeIdentity();
    }
    m_containerRow->setSize(cursor, contentH);
    root()->setSize(cursor, contentH);
  }

  // Peek reveals the visualization and value together; the identity group is the always-visible glyph slot.
  const float identityMain = hasIdentity ? (isVerticalBar ? identitySize.height : identitySize.width) : 0.0F;
  const float peekOffset = applyPeek(cursor, identityMain, m_options.glyphPosition, isVerticalBar);
  m_containerRow->setPosition(isVerticalBar ? 0.0F : peekOffset, isVerticalBar ? peekOffset : 0.0F);

  if (m_gauge != nullptr) {
    syncGaugeProgress(m_readings.fraction());
  }
}

void SysmonWidget::doUpdate(Renderer& renderer) {
  const std::string value = m_readings.text();
  syncValueColor();
  if (m_label != nullptr) {
    m_label->setFontSize(labelFontSize(m_isVerticalBar));
    if (syncLabelText(value)) {
      m_label->measure(renderer);
    }
  }

  static_cast<InputArea*>(root())->setTooltip(m_readings.tooltipRows(value));

  if (m_options.visualization == SysmonVisualization::Gauge) {
    if (m_options.splitsCores()) {
      updateCoreGauges();
      return;
    }
    syncGaugeProgress(m_readings.fraction());
  } else if (m_options.visualization == SysmonVisualization::Graph) {
    m_graph.update(renderer);
  }

  if (m_readings.running()) {
    scheduleNextUpdate(m_readings.sampledAt());
  }
}

void SysmonWidget::onFrameTick(float /*deltaMs*/) { m_graph.tick(); }

bool SysmonWidget::needsFrameTick() const { return m_graph.scrolling(); }

void SysmonWidget::scheduleNextUpdate(std::chrono::steady_clock::time_point latestSampleAt) {
  if (latestSampleAt == std::chrono::steady_clock::time_point{}) {
    m_updateTimer.start(kInitialSampleRetryDelay, [this] { requestUpdate(); });
    return;
  }

  const auto now = std::chrono::steady_clock::now();
  const auto nextExpectedAt = latestSampleAt + m_readings.sampleInterval() + kSamplePublishSlack;
  const auto delay = now < nextExpectedAt ? std::chrono::duration_cast<std::chrono::milliseconds>(nextExpectedAt - now)
                                          : kSampleRetryDelay;
  m_updateTimer.start(delay, [this] { requestUpdate(); });
}
