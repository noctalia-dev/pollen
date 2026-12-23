#pragma once

#include "core/frame_rate_limiter.h"
#include "shell/bar/widgets/sysmon/options.h"
#include "shell/bar/widgets/sysmon/readings.h"
#include "shell/desktop/desktop_widget.h"
#include "system/format_units.h"
#include "ui/palette.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

class ConfigService;
class Glyph;
class Graph;
class Label;
class ProgressBar;
class SystemMonitorService;

enum class DesktopSysmonDisplayMode : std::uint8_t { Graph, Gauge };

enum class DesktopSysmonGaugeLayout : std::uint8_t { Horizontal, Vertical };

class DesktopSysmonWidget : public DesktopWidget {
public:
  struct Options {
    SysmonStat stat = SysmonStat::CpuUsage;
    std::optional<SysmonStat> stat2;
    DesktopSysmonDisplayMode displayMode = DesktopSysmonDisplayMode::Graph;
    DesktopSysmonGaugeLayout gaugeLayout = DesktopSysmonGaugeLayout::Horizontal;
    ColorSpec lineColor = colorSpecFromRole(ColorRole::Primary);
    ColorSpec lineColor2 = colorSpecFromRole(ColorRole::Secondary);
    ColorSpec highlightColor = colorSpecFromRole(ColorRole::Error);
    std::string networkInterface;
    FormatUnits::DecimalByteRateUnit networkSpeedUnit = FormatUnits::DecimalByteRateUnit::Auto;
    bool networkSpeedCompact = false;
    int networkSpeedDecimalPlaces = 1;
    bool showLabel = true;
    float labelMinWidth = 0.0F;
    bool shadow = true;
  };

  DesktopSysmonWidget(SystemMonitorService& monitor, const ConfigService& config, const Options& options);

  void create() override;
  bool applySetting(
      const std::string& key, const WidgetSettingValue& value,
      const std::unordered_map<std::string, WidgetSettingValue>& allSettings, Renderer& renderer
  ) override;
  bool needsFrameTick() const override;
  void onFrameTick(float deltaMs, Renderer& renderer) override;

private:
  void doLayout(Renderer& renderer) override;
  void doUpdate(Renderer& renderer) override;
  std::vector<Label*> fontLabels() const override { return {m_label, m_label2}; }

  void layoutGraphMode(Renderer& renderer);
  void layoutGaugeMode(Renderer& renderer);
  void syncGaugeProgress(double normalized);
  void syncValueColor();
  void syncLabel();
  void clearGraph();
  void updateGraph(Renderer& renderer);
  float scrollProgressForSample(std::chrono::steady_clock::time_point sampledAt) const;
  Color currentValueColor(ColorSpec baseColor) const;

  SystemMonitorService& m_monitor;
  // The readings refer to these.
  SysmonWidgetOptions m_source;
  SysmonWidgetOptions m_source2;
  shell::sysmon::Readings m_readings;
  std::optional<shell::sysmon::Readings> m_readings2;
  DesktopSysmonDisplayMode m_displayMode;
  DesktopSysmonGaugeLayout m_gaugeLayout;
  ColorSpec m_lineColor;
  ColorSpec m_lineColor2;
  ColorSpec m_highlightColor;
  bool m_showLabel;
  float m_labelMinWidth;
  bool m_shadow;

  Glyph* m_glyph = nullptr;
  Glyph* m_glyph2 = nullptr;
  Label* m_label = nullptr;
  Label* m_label2 = nullptr;
  Graph* m_graph = nullptr;
  ProgressBar* m_gauge = nullptr;

  bool m_graphInitialized = false;
  float m_scrollProgress = 1.0F;
  FrameRateLimiter m_redrawLimiter{std::chrono::milliseconds{200}};
  std::chrono::steady_clock::time_point m_lastSampleAt;
  std::string m_lastRawValue;
  std::string m_lastRawValue2;
};
