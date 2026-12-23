#pragma once

#include "render/scene/tooltip_content.h"
#include "shell/bar/widgets/sysmon/options.h"

#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class ConfigService;
class SystemMonitorService;
struct SystemStats;

namespace shell::sysmon {
  const char* statGlyph(SysmonStat stat);
  // A formatted reading as the label shows it, without its unit when units are off.
  std::string displayText(const std::string& raw, bool showUnits);

  // What the system monitor reports for the widget's stat. Keeps the sensors it needs sampled while it lives.
  class Readings {
  public:
    // `options` must outlive the readings.
    Readings(SystemMonitorService* monitor, const ConfigService& config, const SysmonWidgetOptions& options);
    ~Readings();
    Readings(const Readings&) = delete;
    Readings& operator=(const Readings&) = delete;

    bool running() const;

    // "--" without a value.
    std::string text() const;
    std::vector<TooltipRow> tooltipRows(const std::string& currentText) const;
    // How far the value has moved from the activity to the critical threshold, from 0 to 1.
    double highlight() const;
    double highlight(double value) const;
    // The value from 0 to 1. Temperatures and network speeds scale to the range seen so far.
    double fraction();

    // Only while running.
    std::chrono::steady_clock::time_point sampledAt() const;
    std::chrono::steady_clock::duration sampleInterval() const;
    std::vector<float> history(int samples);
    std::vector<double> coreUsage() const;

  private:
    std::pair<double, double> thresholds() const;
    double gradientValue() const;
    double diskFraction(double usedPercent) const;
    double fraction(const SystemStats& stats);
    double rxBytesPerSec(const SystemStats& stats) const;
    double txBytesPerSec(const SystemStats& stats) const;
    FormatUnits::ByteRateLabelStyle speedLabelStyle() const;
    std::optional<std::string> format(SysmonStat stat, const SystemStats& stats) const;
    bool available(SysmonStat stat, const SystemStats& stats) const;

    SystemMonitorService* m_monitor;
    const ConfigService& m_config;
    const SysmonWidgetOptions& m_options;
    std::string m_diskPath;
    double m_rangeMin = 30.0;
    double m_rangeMax = 80.0;
  };
} // namespace shell::sysmon
