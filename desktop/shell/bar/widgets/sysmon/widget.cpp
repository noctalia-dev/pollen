#include "shell/bar/widgets/sysmon/widget.h"

#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "shell/visuals/graph.h"
#include "system/system_monitor_service.h"
#include "ui/builders.h"
#include "ui/controls/flex.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

using namespace shell::sysmon;

namespace {

  // The gauge track is a dimmed version of the gauge fill so it inherits the
  // fill's readability against whatever sits behind it (e.g. a custom capsule).
  ColorSpec gaugeTrackColor(const ColorSpec& fill) {
    ColorSpec track = fill;
    track.alpha *= 0.3F;
    return track;
  }

  constexpr float kGraphLineWidth = 0.75F;
  constexpr auto kSamplePublishSlack = std::chrono::milliseconds(20);
  constexpr auto kSampleRetryDelay = std::chrono::milliseconds(25);
  constexpr auto kInitialSampleRetryDelay = std::chrono::milliseconds(250);
  constexpr float kCoreGaugeGap = 1.0F;

} // namespace

SysmonWidget::SysmonWidget(SystemMonitorService* monitor, ConfigService& configService, SysmonWidgetOptions options)
    : m_options(std::move(options)), m_readings(monitor, configService, m_options),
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
    graphOrGaugeNode = ui::box();
    m_chartBg = static_cast<Box*>(graphOrGaugeNode.get());

    auto graph = std::make_unique<Graph>();
    graph->setLineWidth(kGraphLineWidth * m_contentScale);
    graph->setFillOpacity(0.15F);
    m_graph = static_cast<Graph*>(m_chartBg->addChild(std::move(graph)));
  }

  if (m_options.splitsCores()) {
    auto coreRaw = ui::row({.gap = kCoreGaugeGap * m_contentScale});
    m_coreGaugeRow = static_cast<Flex*>(coreRaw.get());
    graphOrGaugeNode = std::move(coreRaw);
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
  if (m_chartBg != nullptr) {
    RoundedRectStyle bgStyle;
    bgStyle.fill = colorForRole(ColorRole::SurfaceContainer);
    bgStyle.softness = 0.5F;
    m_chartBg->setStyle(bgStyle);
    m_chartBg->setStyleRadius(Style::radiusSm);
  }
  if (m_gauge != nullptr) {
    const ColorSpec base = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface));
    m_gauge->setTrack(gaugeTrackColor(base));
  }
  const ColorSpec coreBase = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface));
  const ColorSpec coreTrack = gaugeTrackColor(coreBase);
  const std::size_t coreCount = std::min(m_coreGauges.size(), m_lastCoreUsage.size());
  for (ProgressBar* gauge : m_coreGauges) {
    gauge->setTrack(coreTrack);
  }
  // Fills read the cached per-core values so a palette change recolors immediately instead of
  // waiting for the next 1s sample tick.
  for (std::size_t i = 0; i < coreCount; ++i) {
    m_coreGauges[i]->setFill(currentValueColor(coreBase, m_lastCoreUsage[i]));
  }
  syncValueColor();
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
  if (m_graph != nullptr) {
    m_graph->setColor(valueColor);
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

void SysmonWidget::syncCoreGauge() {
  if (!m_readings.running()) {
    m_lastCoreUsage.clear();
    for (ProgressBar* gauge : m_coreGauges) {
      gauge->setProgress(0.0F);
    }
    return;
  }

  // Per-core ticks never advance sampledAt, so split gauges self-schedule on the sampler's own
  // fixed cadence rather than the history-driven timing the graph uses.
  m_updateTimer.start(SystemMonitorService::kCpuCoreInterval, [this] { requestUpdate(); });

  std::vector<double> cores = m_readings.coreUsage();
  if (cores.empty()) {
    return;
  }

  if (cores.size() != m_coreGauges.size()) {
    rebuildCoreGauge(cores.size());
  }

  for (std::size_t i = 0; i < m_coreGauges.size(); ++i) {
    m_coreGauges[i]->setProgress(static_cast<float>(std::clamp(cores[i] / 100.0, 0.0, 1.0)));
  }
  m_lastCoreUsage = std::move(cores);
  requestRedraw();
}

void SysmonWidget::rebuildCoreGauge(std::size_t coreCount) {
  m_coreGauges.clear();
  while (!m_coreGaugeRow->children().empty()) {
    m_coreGaugeRow->removeChild(m_coreGaugeRow->children().front().get());
  }

  const ColorSpec track = gaugeTrackColor(widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)));
  m_coreGauges.reserve(coreCount);
  for (std::size_t i = 0; i < coreCount; ++i) {
    m_coreGauges.push_back(
        static_cast<ProgressBar*>(m_coreGaugeRow->addChild(ui::progressBar({.track = track, .progress = 0.0F})))
    );
  }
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
  if (m_options.visualization == SysmonVisualization::Gauge && m_coreGaugeRow != nullptr) {
    const float coreThickness = std::max(2.0F, roundf(baseSize * 0.2F));
    const float coreGap = kCoreGaugeGap * m_contentScale;
    m_coreGaugeRow->setDirection(isVerticalBar ? FlexDirection::Vertical : FlexDirection::Horizontal);
    if (!m_coreGauges.empty()) {
      const auto coreCount = static_cast<float>(m_coreGauges.size());
      const float coresExtent = coreCount * coreThickness + (coreCount - 1.0F) * coreGap;
      if (isVerticalBar) {
        visualizationW = std::max(identitySize.width, gaugeStem);
        visualizationH = coresExtent;
      } else {
        visualizationW = coresExtent;
        visualizationH = gaugeStem;
      }
      for (ProgressBar* gauge : m_coreGauges) {
        gauge->setOrientation(isVerticalBar ? ProgressBarOrientation::Horizontal : ProgressBarOrientation::Vertical);
        gauge->setRadius(coreThickness / 2.0F);
        const float gaugeW = isVerticalBar ? visualizationW : coreThickness;
        const float gaugeH = isVerticalBar ? coreThickness : visualizationH;
        gauge->setSize(gaugeW, gaugeH);
      }
      m_coreGaugeRow->setSize(visualizationW, visualizationH);
      visualizationNode = m_coreGaugeRow;
    }
  } else if (m_options.visualization == SysmonVisualization::Gauge && m_gauge != nullptr) {
    const float gaugeThickness = std::max(3.0F, roundf(baseSize * 0.3F));
    if (isVerticalBar) {
      visualizationW = std::max(identitySize.width, gaugeStem);
      visualizationH = gaugeThickness;
      m_gauge->setOrientation(ProgressBarOrientation::Horizontal);
      m_gauge->setRadius(visualizationH / 2.0F);
    } else {
      visualizationW = gaugeThickness;
      visualizationH = gaugeStem;
      m_gauge->setOrientation(ProgressBarOrientation::Vertical);
      m_gauge->setRadius(visualizationW / 2.0F);
    }
    m_gauge->setSize(visualizationW, visualizationH);
    visualizationNode = m_gauge;
  } else if (m_options.visualization == SysmonVisualization::Graph && m_chartBg != nullptr) {
    visualizationW =
        isVerticalBar ? std::min(50.0F * m_contentScale, std::max(1.0F, containerWidth)) : 50.0F * m_contentScale;
    visualizationH = hasIdentity ? identitySize.height : std::round(baseSize * 1.2F);
    m_chartBg->setSize(visualizationW, visualizationH);
    if (m_graph != nullptr) {
      m_graph->setPosition(0.0F, 0.0F);
      m_graph->setSize(visualizationW, visualizationH);
    }
    visualizationNode = m_chartBg;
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
      syncCoreGauge();
      return;
    }
    syncGaugeProgress(m_readings.fraction());
  } else if (m_options.visualization == SysmonVisualization::Graph) {
    if (m_readings.running()) {
      updateGraph(renderer);
    } else {
      clearGraph();
    }
  }

  if (m_readings.running()) {
    scheduleNextUpdate(m_readings.sampledAt());
  }
}

void SysmonWidget::onFrameTick(float deltaMs) {
  (void)deltaMs;
  if (m_graph == nullptr || m_scrollProgress >= 1.0F) {
    m_redrawLimiter.reset();
    return;
  }
  if (!m_redrawLimiter.shouldStep([this] { requestRedraw(); })) {
    return;
  }
  m_scrollProgress = scrollProgressForSample(m_lastSampleAt);
  m_graph->setScroll(m_scrollProgress);
  if (m_scrollProgress < 1.0F) {
    requestRedraw();
  } else {
    m_redrawLimiter.reset();
  }
}

bool SysmonWidget::needsFrameTick() const {
  return m_options.visualization == SysmonVisualization::Graph && m_scrollProgress < 1.0F;
}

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

void SysmonWidget::clearGraph() {
  if (m_graph == nullptr || !m_graphInitialized) {
    return;
  }

  m_graph->setValues({});
  m_graphInitialized = false;
  m_lastSampleAt = {};
  m_scrollProgress = 1.0F;
  requestRedraw();
}

void SysmonWidget::updateGraph(Renderer& renderer) {
  const auto latestSampleAt = m_readings.sampledAt();
  const bool newData = latestSampleAt != m_lastSampleAt;
  if (!newData && m_graphInitialized) {
    return;
  }

  auto data = m_readings.history(kHistorySamples);
  if (data.size() < 4) {
    return;
  }
  m_graph->setValues(std::move(data));
  m_graph->sync(renderer);
  m_graphInitialized = true;
  m_lastSampleAt = latestSampleAt;
  m_scrollProgress = scrollProgressForSample(m_lastSampleAt);
  m_graph->setScroll(m_scrollProgress);
  requestRedraw();
}

float SysmonWidget::scrollProgressForSample(std::chrono::steady_clock::time_point sampledAt) const {
  if (sampledAt == std::chrono::steady_clock::time_point{}) {
    return 1.0F;
  }

  const auto sampleInterval = m_readings.sampleInterval();
  if (sampleInterval.count() <= 0) {
    return 1.0F;
  }

  const auto elapsed = std::chrono::steady_clock::now() - sampledAt;
  const auto clamped = std::clamp(elapsed, std::chrono::steady_clock::duration::zero(), sampleInterval);
  return std::chrono::duration<float>(clamped).count() / std::chrono::duration<float>(sampleInterval).count();
}
