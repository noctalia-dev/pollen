#include "shell/desktop/widgets/desktop_sysmon_widget.h"

#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "render/text/glyph_registry.h"
#include "shell/visuals/graph.h"
#include "system/system_monitor_service.h"
#include "ui/builders.h"
#include "ui/controls/progress_bar.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <utility>

using shell::sysmon::statGlyph;

namespace {

  constexpr float kBaseWidth = 180.0F;
  constexpr float kBaseHeight = 80.0F;
  constexpr float kGraphLineWidth = 0.75F;

  ColorSpec gaugeTrackColor(const ColorSpec& fill) {
    ColorSpec track = fill;
    track.alpha *= 0.3F;
    return track;
  }

  SysmonWidgetOptions sourceOptions(const DesktopSysmonWidget::Options& options, SysmonStat stat) {
    return {
        .stat = stat,
        .networkInterface = options.networkInterface,
        .networkSpeedUnit = options.networkSpeedUnit,
        .networkSpeedCompact = options.networkSpeedCompact,
        .networkSpeedDecimalPlaces = options.networkSpeedDecimalPlaces,
    };
  }

  struct GlyphInkBounds {
    float left = 0.0F;
    float right = 0.0F;
    float width() const noexcept { return right - left; }
  };

  GlyphInkBounds glyphHorizontalInkBounds(float boxWidth, const TextMetrics& metrics) {
    const float halfSpan = (metrics.right - metrics.left) * 0.5F;
    return {
        .left = boxWidth * 0.5F - halfSpan,
        .right = boxWidth * 0.5F + halfSpan,
    };
  }

  TextMetrics glyphMetricsFor(Renderer& renderer, const char* glyphName, float glyphSize) {
    const char32_t codepoint = GlyphRegistry::lookup(glyphName);
    if (codepoint == 0) {
      return {};
    }
    return renderer.measureGlyph(codepoint, glyphSize);
  }

} // namespace

DesktopSysmonWidget::DesktopSysmonWidget(
    SystemMonitorService& monitor, const ConfigService& config, const Options& options
)
    : m_monitor(monitor), m_source(sourceOptions(options, options.stat)),
      m_source2(sourceOptions(options, options.stat2.value_or(options.stat))), m_readings(&monitor, config, m_source),
      m_displayMode(options.displayMode), m_gaugeLayout(options.gaugeLayout), m_lineColor(options.lineColor),
      m_lineColor2(options.lineColor2), m_highlightColor(options.highlightColor), m_showLabel(options.showLabel),
      m_labelMinWidth(options.labelMinWidth), m_shadow(options.shadow) {
  if (options.stat2.has_value()) {
    m_readings2.emplace(&monitor, config, m_source2);
  }
}

void DesktopSysmonWidget::create() {
  auto rootNode = ui::node({});

  auto glyph = ui::glyph({
      .out = &m_glyph,
      .glyph = statGlyph(m_source.stat),
  });
  rootNode->addChild(std::move(glyph));

  if (m_displayMode == DesktopSysmonDisplayMode::Graph) {
    auto graph = std::make_unique<Graph>();
    graph->setLineWidth(kGraphLineWidth);
    graph->setFillOpacity(0.2F);
    m_graph = static_cast<Graph*>(rootNode->addChild(std::move(graph)));

    if (m_readings2.has_value()) {
      auto glyph2 = ui::glyph({
          .out = &m_glyph2,
          .glyph = statGlyph(m_source2.stat),
      });
      rootNode->addChild(std::move(glyph2));
    }
  } else {
    m_gauge = static_cast<ProgressBar*>(rootNode->addChild(
        ui::progressBar({
            .fill = m_lineColor,
            .track = gaugeTrackColor(m_lineColor),
            .progress = 0.0F,
        })
    ));
  }

  if (m_showLabel) {
    const ColorSpec shadow = colorSpecFromRole(ColorRole::Shadow, 0.3F);
    auto label = ui::label({
        .out = &m_label,
        .font = {.weight = FontWeight::Medium},
        .minWidth = m_labelMinWidth > 0.0F ? std::optional<float>{m_labelMinWidth} : std::nullopt,
    });
    if (m_shadow) {
      label->setShadow(shadow, Style::textShadowOffsetX, Style::textShadowOffsetY);
    }
    rootNode->addChild(std::move(label));

    if (m_displayMode == DesktopSysmonDisplayMode::Graph && m_readings2.has_value()) {
      auto label2 = ui::label({
          .out = &m_label2,
          .font = {.weight = FontWeight::Medium},
      });
      if (m_shadow) {
        label2->setShadow(shadow, Style::textShadowOffsetX, Style::textShadowOffsetY);
      }
      rootNode->addChild(std::move(label2));
    }
  }

  setRoot(std::move(rootNode));
}

bool DesktopSysmonWidget::needsFrameTick() const {
  if (m_displayMode == DesktopSysmonDisplayMode::Gauge) {
    return true;
  }
  return m_scrollProgress < 1.0F;
}

void DesktopSysmonWidget::onFrameTick(float deltaMs, Renderer& renderer) {
  (void)deltaMs;
  if (m_displayMode == DesktopSysmonDisplayMode::Gauge) {
    if (!m_redrawLimiter.shouldStep([this] { requestFrameTick(); })) {
      return;
    }
    syncLabel();
    syncGaugeProgress(m_readings.fraction());
    syncValueColor();
    requestRedraw();
    return;
  }

  if (!m_redrawLimiter.shouldStep([this] { requestFrameTick(); })) {
    return;
  }
  if (m_readings.running()) {
    const auto latestSampleAt = m_readings.sampledAt();
    if (latestSampleAt != std::chrono::steady_clock::time_point{} && latestSampleAt != m_lastSampleAt) {
      updateGraph(renderer);
      syncLabel();
    }
  } else {
    clearGraph();
    syncLabel();
  }

  m_scrollProgress = scrollProgressForSample(m_lastSampleAt);
  if (m_graph != nullptr) {
    m_graph->setScroll(m_scrollProgress);
  }
  requestRedraw();
}

bool DesktopSysmonWidget::applySetting(
    const std::string& key, const WidgetSettingValue& value,
    const std::unordered_map<std::string, WidgetSettingValue>& allSettings, Renderer& renderer
) {
  if (key == "display" || key == "stat" || key == "stat2" || key == "show_label") {
    (void)value;
    (void)allSettings;
    (void)renderer;
    return false;
  }
  if (key == "gauge_layout") {
    if (const auto* v = std::get_if<std::string>(&value)) {
      m_gaugeLayout = *v == "vertical" ? DesktopSysmonGaugeLayout::Vertical : DesktopSysmonGaugeLayout::Horizontal;
      requestLayout();
      return true;
    }
    return false;
  }
  if (key == "highlight_color") {
    if (const auto* v = std::get_if<std::string>(&value)) {
      m_highlightColor = colorSpecFromConfigString(*v, key);
      syncValueColor();
      requestRedraw();
      return true;
    }
    return false;
  }
  if (key == "label_min_width") {
    if (const auto* v = std::get_if<std::int64_t>(&value)) {
      m_labelMinWidth = static_cast<float>(*v);
      if (m_label != nullptr) {
        m_label->setMinWidth(m_labelMinWidth > 0.0F ? m_labelMinWidth * m_contentScale : 0.0F);
      }
      requestLayout();
      return true;
    }
    return false;
  }
  if (key == "network_speed_unit") {
    if (const auto* v = std::get_if<std::string>(&value)) {
      m_source.networkSpeedUnit = m_source2.networkSpeedUnit = FormatUnits::decimalByteRateUnitFromString(*v);
      syncLabel();
      requestRedraw();
      return true;
    }
    return false;
  }
  if (key == "network_speed_compact") {
    if (const auto* v = std::get_if<bool>(&value)) {
      m_source.networkSpeedCompact = m_source2.networkSpeedCompact = *v;
      syncLabel();
      requestRedraw();
      return true;
    }
    return false;
  }
  if (key == "network_speed_decimal_places") {
    if (const auto* v = std::get_if<std::int64_t>(&value)) {
      const auto decimalPlaces = std::clamp(
          *v, static_cast<std::int64_t>(FormatUnits::kMinCompactByteRateDecimalPlaces),
          static_cast<std::int64_t>(FormatUnits::kMaxCompactByteRateDecimalPlaces)
      );
      m_source.networkSpeedDecimalPlaces = m_source2.networkSpeedDecimalPlaces = static_cast<int>(decimalPlaces);
      syncLabel();
      requestRedraw();
      return true;
    }
    return false;
  }
  if (key == "color") {
    if (const auto* v = std::get_if<std::string>(&value)) {
      m_lineColor = colorSpecFromConfigString(*v, key);
      if (m_gauge != nullptr) {
        m_gauge->setTrack(gaugeTrackColor(m_lineColor));
      }
      syncValueColor();
      if (m_displayMode == DesktopSysmonDisplayMode::Graph) {
        layout(renderer);
      } else {
        requestRedraw();
      }
      return true;
    }
    return false;
  }
  if (key == "color2") {
    if (const auto* v = std::get_if<std::string>(&value)) {
      m_lineColor2 = colorSpecFromConfigString(*v, key);
      layout(renderer);
      return true;
    }
    return false;
  }
  if (key == "shadow") {
    if (const auto* v = std::get_if<bool>(&value)) {
      m_shadow = *v;
      const ColorSpec shadow = colorSpecFromRole(ColorRole::Shadow, 0.3F);
      for (Glyph* glyph : {m_glyph, m_glyph2}) {
        if (glyph != nullptr) {
          if (m_shadow) {
            glyph->setShadow(shadow, Style::textShadowOffsetX, Style::textShadowOffsetY);
          } else {
            glyph->clearShadow();
          }
        }
      }
      for (Label* label : {m_label, m_label2}) {
        if (label != nullptr) {
          if (m_shadow) {
            label->setShadow(shadow, Style::textShadowOffsetX, Style::textShadowOffsetY);
          } else {
            label->clearShadow();
          }
        }
      }
      return true;
    }
    return false;
  }
  return DesktopWidget::applySetting(key, value, allSettings, renderer);
}

void DesktopSysmonWidget::doLayout(Renderer& renderer) {
  if (root() == nullptr || m_glyph == nullptr) {
    return;
  }

  if (m_displayMode == DesktopSysmonDisplayMode::Gauge) {
    layoutGaugeMode(renderer);
    return;
  }
  layoutGraphMode(renderer);
}

void DesktopSysmonWidget::layoutGaugeMode(Renderer& renderer) {
  const float scale = m_contentScale;
  const float gap = Style::spaceXs * scale;
  const ColorSpec shadow = colorSpecFromRole(ColorRole::Shadow, 0.3F);
  const bool stacked = m_gaugeLayout == DesktopSysmonGaugeLayout::Vertical;

  m_glyph->setGlyphSize(Style::baseGlyphSize * scale);
  if (m_shadow) {
    m_glyph->setShadow(shadow, Style::textShadowOffsetX, Style::textShadowOffsetY);
  }
  m_glyph->measure(renderer);
  const float glyphH = m_glyph->height();

  if (m_label != nullptr) {
    m_label->setFontSize((stacked ? Style::fontSizeCaption : Style::fontSizeBody) * scale);
    m_label->setMinWidth(m_labelMinWidth > 0.0F ? m_labelMinWidth * scale : 0.0F);
    m_label->measure(renderer);
  }
  const float labelW = m_label != nullptr ? m_label->width() : 0.0F;
  const float labelH = m_label != nullptr ? m_label->height() : 0.0F;

  if (m_gauge == nullptr) {
    return;
  }

  const float baseSize = Style::fontSizeBody * scale;
  const float gaugeStem = std::round(baseSize * 0.85F);
  const float gaugeThickness = std::max(3.0F, roundf(baseSize * 0.3F));
  const float glyphSize = Style::baseGlyphSize * scale;
  const TextMetrics glyphMetrics = glyphMetricsFor(renderer, statGlyph(m_source.stat), glyphSize);
  const GlyphInkBounds ink = glyphHorizontalInkBounds(m_glyph->width(), glyphMetrics);

  if (stacked) {
    m_gauge->setOrientation(ProgressBarOrientation::Horizontal);
    const float trackW = std::max(ink.width(), gaugeStem);
    const float trackH = gaugeThickness;
    m_gauge->setRadius(trackH / 2.0F);
    float contentW = trackW;
    if (m_label != nullptr) {
      contentW = std::max(contentW, labelW);
    }
    const float glyphX = std::round((contentW - ink.width()) * 0.5F - ink.left);
    m_glyph->setPosition(glyphX, 0.0F);
    m_gauge->setPosition(std::round((contentW - trackW) * 0.5F), glyphH + gap);
    m_gauge->setSize(trackW, trackH);
    float totalH = glyphH + gap + trackH;
    if (m_label != nullptr) {
      m_label->setPosition(std::round((contentW - labelW) * 0.5F), totalH + gap);
      totalH += gap + labelH;
    }
    root()->setSize(contentW, totalH);
  } else {
    m_gauge->setOrientation(ProgressBarOrientation::Vertical);
    const float gaugeW = gaugeThickness;
    const float gaugeH = gaugeStem;
    m_gauge->setRadius(gaugeW / 2.0F);
    float contentH = std::max(glyphH, gaugeH);
    if (m_label != nullptr) {
      contentH = std::max(contentH, labelH);
    }
    const float gaugeY = std::round((contentH - gaugeH) * 0.5F);
    const float glyphX = std::round(std::max(0.0F, -ink.left));
    m_glyph->setPosition(glyphX, std::round((contentH - glyphH) * 0.5F));
    const float gaugeX = std::round(glyphX + ink.right + gap);
    m_gauge->setPosition(gaugeX, gaugeY);
    m_gauge->setSize(gaugeW, gaugeH);
    float totalW = gaugeX + gaugeW;
    if (m_label != nullptr) {
      m_label->setPosition(totalW + gap, std::round((contentH - labelH) * 0.5F));
      totalW = m_label->x() + labelW;
    }
    root()->setSize(totalW, contentH);
  }

  syncGaugeProgress(m_readings.fraction());
  syncValueColor();
}

void DesktopSysmonWidget::layoutGraphMode(Renderer& renderer) {
  const float scale = m_contentScale;
  const float fontSize = Style::fontSizeCaption * scale;
  const float glyphSize = Style::baseGlyphSize * scale;
  const float groupGap = Style::spaceXs * scale;
  const float legendGap = Style::spaceMd * scale;
  const ColorSpec shadow = colorSpecFromRole(ColorRole::Shadow, 0.3F);

  m_graph->setColor(m_lineColor);
  if (m_readings2.has_value()) {
    m_graph->setColor2(m_lineColor2);
  }
  m_graph->setLineWidth(kGraphLineWidth * scale);

  auto measureGroup = [&](Glyph* glyph, Label* label, const ColorSpec& color, float& width, float& height) {
    glyph->setGlyphSize(glyphSize);
    glyph->setColor(color);
    if (m_shadow) {
      glyph->setShadow(shadow, Style::textShadowOffsetX, Style::textShadowOffsetY);
    }
    glyph->measure(renderer);
    width = glyph->width();
    height = glyph->height();
    if (label != nullptr) {
      label->setFontSize(fontSize);
      label->setColor(color);
      label->measure(renderer);
      width += groupGap + label->width();
      height = std::max(height, label->height());
    }
  };

  float w1 = 0.0F, h1 = 0.0F;
  measureGroup(m_glyph, m_label, m_lineColor, w1, h1);

  float w2 = 0.0F, h2 = 0.0F;
  if (m_glyph2 != nullptr) {
    measureGroup(m_glyph2, m_label2, m_lineColor2, w2, h2);
  }

  const float totalW = kBaseWidth * scale;
  const float chartH = kBaseHeight * scale;

  const float headerW = (m_glyph2 != nullptr) ? (w1 + legendGap + w2) : w1;
  const float headerH = std::max(h1, h2);
  const float contentW = std::max(totalW, headerW);

  m_graph->setPosition(0.0F, 0.0F);
  m_graph->setSize(contentW, chartH);
  m_graph->sync(renderer);

  const float headerY = chartH + Style::spaceSm * scale;
  float x = std::round((contentW - headerW) * 0.5F);

  auto placeGroup = [&](Glyph* glyph, Label* label) {
    glyph->setPosition(x, headerY + std::round((headerH - glyph->height()) * 0.5F));
    x += glyph->width();
    if (label != nullptr) {
      x += groupGap;
      label->setPosition(x, headerY + std::round((headerH - label->height()) * 0.5F));
      x += label->width();
    }
  };

  placeGroup(m_glyph, m_label);
  if (m_glyph2 != nullptr) {
    x += legendGap;
    placeGroup(m_glyph2, m_label2);
  }

  root()->setSize(contentW, headerY + headerH);
}

void DesktopSysmonWidget::doUpdate(Renderer& renderer) {
  if (m_displayMode == DesktopSysmonDisplayMode::Gauge) {
    syncLabel();
    syncGaugeProgress(m_readings.fraction());
    syncValueColor();
    return;
  }

  if (m_readings.running()) {
    updateGraph(renderer);
  } else {
    clearGraph();
  }
  syncLabel();
}

void DesktopSysmonWidget::syncGaugeProgress(double normalized) {
  if (m_gauge == nullptr) {
    return;
  }

  const bool stacked = m_gaugeLayout == DesktopSysmonGaugeLayout::Vertical;
  const float fillAxis = stacked ? m_gauge->width() : m_gauge->height();
  const float progress = (fillAxis > 0.0F && normalized * fillAxis < 1.0F) ? 0.0F : static_cast<float>(normalized);
  m_gauge->setProgress(progress);
  requestRedraw();
}

void DesktopSysmonWidget::syncValueColor() {
  const Color valueColor = currentValueColor(m_lineColor);
  if (m_glyph != nullptr) {
    m_glyph->setColor(valueColor);
  }
  if (m_label != nullptr) {
    m_label->setColor(valueColor);
  }
  if (m_gauge != nullptr) {
    m_gauge->setFill(valueColor);
    m_gauge->setTrack(gaugeTrackColor(m_lineColor));
  }
}

Color DesktopSysmonWidget::currentValueColor(ColorSpec baseColor) const {
  const Color base = resolveColorSpec(baseColor);
  const Color highlight = resolveColorSpec(m_highlightColor);
  return lerpHsvChromaWeighted(base, highlight, static_cast<float>(m_readings.highlight()));
}

void DesktopSysmonWidget::syncLabel() {
  if (m_label == nullptr) {
    return;
  }

  std::string text = m_readings.text();
  if (text != m_lastRawValue) {
    m_lastRawValue = text;
    m_label->setText(text);
    requestRedraw();
  }

  if (m_label2 != nullptr && m_readings2.has_value()) {
    std::string text2 = m_readings2->text();
    if (text2 != m_lastRawValue2) {
      m_lastRawValue2 = text2;
      m_label2->setText(text2);
      requestRedraw();
    }
  }
}

void DesktopSysmonWidget::clearGraph() {
  if (m_graph == nullptr || !m_graphInitialized) {
    return;
  }

  m_graph->setValues({});
  m_graph->setValues2({});
  m_graphInitialized = false;
  m_lastSampleAt = {};
  m_scrollProgress = 1.0F;
  requestRedraw();
}

void DesktopSysmonWidget::updateGraph(Renderer& renderer) {
  if (m_graph == nullptr || !m_readings.running()) {
    return;
  }

  // The history grows more slowly than Readings::sampledAt() advances.
  const auto latestSampleAt = m_monitor.history(1).back().sampledAt;
  if (latestSampleAt == m_lastSampleAt && m_graphInitialized) {
    return;
  }

  m_graph->setValues(m_readings.history(SystemMonitorService::kHistorySize));
  if (m_readings2.has_value()) {
    m_graph->setValues2(m_readings2->history(SystemMonitorService::kHistorySize));
  }

  m_graph->sync(renderer);
  m_graphInitialized = true;
  m_lastSampleAt = latestSampleAt;
  m_scrollProgress = scrollProgressForSample(m_lastSampleAt);
  m_graph->setScroll(m_scrollProgress);
  requestRedraw();
}

float DesktopSysmonWidget::scrollProgressForSample(std::chrono::steady_clock::time_point sampledAt) const {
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
