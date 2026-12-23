#pragma once

#include "core/frame_rate_limiter.h"
#include "core/timer_manager.h"
#include "shell/bar/widget.h"
#include "shell/bar/widget_custom_image.h"
#include "shell/bar/widgets/sysmon/options.h"
#include "shell/bar/widgets/sysmon/readings.h"
#include "ui/controls/flex.h"
#include "ui/palette.h"
#include "ui/signal.h"

#include <chrono>
#include <optional>
#include <string>
#include <vector>

class Box;
class ConfigService;
class Glyph;
class Graph;
class Image;
class Label;
class ProgressBar;
class SystemMonitorService;

class SysmonWidget : public Widget {
public:
  SysmonWidget(SystemMonitorService* monitor, ConfigService& configService, SysmonWidgetOptions options);

  void create() override;

private:
  void doLayout(Renderer& renderer, float containerWidth, float containerHeight) override;
  void doUpdate(Renderer& renderer) override;
  void onFrameTick(float deltaMs) override;
  bool needsFrameTick() const override;
  bool syncLabelText(const std::string& raw);
  void syncGaugeProgress(double normalized);
  void syncCoreGauge();
  void rebuildCoreGauge(std::size_t coreCount);
  void scheduleNextUpdate(std::chrono::steady_clock::time_point latestSampleAt);
  void clearGraph();
  void syncVisualPalette();
  void syncValueColor();
  void syncIdentity(Renderer& renderer);
  LayoutSize layoutIdentityGroup(float gap);
  void updateGraph(Renderer& renderer);
  float iconWidth() const;
  float iconHeight() const;
  void setIconPosition(float x, float y);
  float scrollProgressForSample(std::chrono::steady_clock::time_point sampledAt) const;
  Color currentValueColor(ColorSpec baseColor, std::optional<double> value = std::nullopt);

  const SysmonWidgetOptions m_options;
  shell::sysmon::Readings m_readings;
  WidgetCustomImage m_customImage;
  std::string m_lastRawValue;
  bool m_isVerticalBar = false;
  bool m_lastLabelVertical = false;

  Glyph* m_glyph = nullptr;
  Image* m_image = nullptr;
  Label* m_label = nullptr;
  Label* m_customLabel = nullptr;
  Box* m_identityGroup = nullptr;
  Flex* m_containerRow = nullptr;

  static constexpr int kHistorySamples = 30;
  bool m_graphInitialized = false;
  std::chrono::steady_clock::time_point m_lastSampleAt;
  Box* m_chartBg = nullptr;
  Graph* m_graph = nullptr;
  float m_scrollProgress = 1.0F;
  Timer m_updateTimer;
  FrameRateLimiter m_redrawLimiter{std::chrono::milliseconds{200}};

  // Gauge mode
  ProgressBar* m_gauge = nullptr;

  // Per-core split gauges (show_cpu_cores). The row repopulates whenever the sampler's core
  // count changes, because an entry's position is not its core id.
  Flex* m_coreGaugeRow = nullptr;
  std::vector<ProgressBar*> m_coreGauges;
  std::vector<double> m_lastCoreUsage;

  Signal<>::ScopedConnection m_paletteConn;
};
