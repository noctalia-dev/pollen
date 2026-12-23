#pragma once

#include "core/timer_manager.h"
#include "shell/bar/widget.h"
#include "shell/bar/widget_custom_image.h"
#include "shell/bar/widgets/sysmon/core_gauges.h"
#include "shell/bar/widgets/sysmon/history_graph.h"
#include "shell/bar/widgets/sysmon/options.h"
#include "shell/bar/widgets/sysmon/readings.h"
#include "ui/controls/flex.h"
#include "ui/palette.h"
#include "ui/signal.h"

#include <chrono>
#include <optional>
#include <string>

class Box;
class ConfigService;
class Glyph;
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
  void updateCoreGauges();
  void scheduleNextUpdate(std::chrono::steady_clock::time_point latestSampleAt);
  void syncVisualPalette();
  void syncCoreGaugeColors();
  void syncValueColor();
  void syncIdentity(Renderer& renderer);
  LayoutSize layoutIdentityGroup(float gap);
  float iconWidth() const;
  float iconHeight() const;
  void setIconPosition(float x, float y);
  Color currentValueColor(ColorSpec baseColor, std::optional<double> value = std::nullopt);

  const SysmonWidgetOptions m_options;
  shell::sysmon::Readings m_readings;
  shell::sysmon::HistoryGraph m_graph;
  shell::sysmon::CoreGauges m_coreGauges;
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

  Timer m_updateTimer;

  ProgressBar* m_gauge = nullptr;

  Signal<>::ScopedConnection m_paletteConn;
};
