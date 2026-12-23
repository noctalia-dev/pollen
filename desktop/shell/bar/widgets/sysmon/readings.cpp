#include "shell/bar/widgets/sysmon/readings.h"

#include "config/config_service.h"
#include "i18n/i18n.h"
#include "system/system_monitor_service.h"
#include "util/file_utils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>

namespace {
  constexpr double kBytesPerMb = 1000.0 * 1000.0;
  constexpr double kFreqFallbackCeilingMhz = 5000.0;

  double gradientFactor(double value, double activityThreshold, double criticalThreshold) {
    // Tint the value sits at right when it first crosses the activity threshold, so "active" is
    // immediately visible rather than fading in from nothing.
    constexpr double kActivityOnset = 0.25;
    const double clampedValue = std::max(value, 0.0);
    const double clampedCritical = std::max(criticalThreshold, 0.0);
    if (clampedCritical <= 0.0 || clampedValue <= 0.0) {
      return 0.0;
    }

    const double clampedActivity = std::clamp(activityThreshold, 0.0, clampedCritical);
    // Below the activity threshold: stay at the default color.
    if (clampedValue <= clampedActivity) {
      return 0.0;
    }
    // At or above the critical threshold: full highlight.
    if (clampedValue >= clampedCritical) {
      return 1.0;
    }
    // Between the two: jump to the onset tint, then ramp the rest of the way to full.
    const double t = (clampedValue - clampedActivity) / (clampedCritical - clampedActivity);
    return kActivityOnset + (1.0 - kActivityOnset) * t;
  }

  bool isVramStat(SysmonStat stat) { return stat == SysmonStat::GpuVram || stat == SysmonStat::GpuVramUsed; }

  bool isDiskStat(SysmonStat stat) {
    return stat == SysmonStat::DiskUsedPct
        || stat == SysmonStat::DiskUsed
        || stat == SysmonStat::DiskFreePct
        || stat == SysmonStat::DiskFree;
  }

  constexpr std::array<SysmonStat, 16> kTooltipStats{
      SysmonStat::CpuUsage,    SysmonStat::CpuTemp,  SysmonStat::CpuFreq,     SysmonStat::GpuTemp,
      SysmonStat::GpuUsage,    SysmonStat::GpuVram,  SysmonStat::GpuVramUsed, SysmonStat::RamUsed,
      SysmonStat::RamPct,      SysmonStat::SwapPct,  SysmonStat::DiskUsedPct, SysmonStat::DiskUsed,
      SysmonStat::DiskFreePct, SysmonStat::DiskFree, SysmonStat::NetRx,       SysmonStat::NetTx,
  };

  double usedPercent(std::uint64_t used, std::uint64_t total) {
    return 100.0 * static_cast<double>(used) / static_cast<double>(total);
  }

  std::optional<double> vramPercent(const SystemStats& stats) {
    if (stats.gpuVramUsedBytes.has_value() && stats.gpuVramTotalBytes.has_value() && *stats.gpuVramTotalBytes > 0) {
      return usedPercent(*stats.gpuVramUsedBytes, *stats.gpuVramTotalBytes);
    }
    return std::nullopt;
  }

  std::optional<double> swapPercent(const SystemStats& stats) {
    return stats.swapTotalMb > 0 ? std::optional{usedPercent(stats.swapUsedMb, stats.swapTotalMb)} : std::nullopt;
  }

  std::optional<std::string> formatPercent(std::optional<double> percent) {
    return percent.has_value() ? std::optional{std::format("{:.0F}%", *percent)} : std::nullopt;
  }

  std::string statDisplayName(SysmonStat stat) {
    switch (stat) {
    case SysmonStat::CpuUsage:
      return i18n::tr("bar.widgets.sysmon.cpu");
    case SysmonStat::CpuTemp:
      return i18n::tr("bar.widgets.sysmon.cpu-temp");
    case SysmonStat::CpuFreq:
      return i18n::tr("bar.widgets.sysmon.cpu-freq");
    case SysmonStat::GpuTemp:
      return i18n::tr("bar.widgets.sysmon.gpu-temp");
    case SysmonStat::GpuUsage:
      return i18n::tr("bar.widgets.sysmon.gpu-usage");
    case SysmonStat::GpuVram:
    case SysmonStat::GpuVramUsed:
      return i18n::tr("bar.widgets.sysmon.gpu-vram");
    case SysmonStat::RamUsed:
    case SysmonStat::RamPct:
      return i18n::tr("bar.widgets.sysmon.ram");
    case SysmonStat::SwapPct:
      return i18n::tr("bar.widgets.sysmon.swap");
    case SysmonStat::DiskUsedPct:
      return i18n::tr("bar.widgets.sysmon.disk-used-pct");
    case SysmonStat::DiskUsed:
      return i18n::tr("bar.widgets.sysmon.disk-used");
    case SysmonStat::DiskFreePct:
      return i18n::tr("bar.widgets.sysmon.disk-free-pct");
    case SysmonStat::DiskFree:
      return i18n::tr("bar.widgets.sysmon.disk-free");
    case SysmonStat::NetRx:
      return i18n::tr("bar.widgets.sysmon.download");
    case SysmonStat::NetTx:
      return i18n::tr("bar.widgets.sysmon.upload");
    }
    return i18n::tr("bar.widgets.sysmon.system");
  }
} // namespace

namespace shell::sysmon {
  std::string displayText(const std::string& raw, bool showUnits) {
    if (showUnits) {
      return raw;
    }

    if (raw.size() >= 2 && raw.back() == '%') {
      return raw.substr(0, raw.size() - 1);
    }

    const auto isSpace = [](char ch) { return std::isspace(static_cast<unsigned char>(ch)) != 0; };

    std::size_t end = raw.size();
    while (end > 0 && isSpace(raw[end - 1])) {
      --end;
    }
    if (end == 0) {
      return raw;
    }

    std::size_t lastDigit = end;
    while (lastDigit > 0 && !std::isdigit(static_cast<unsigned char>(raw[lastDigit - 1]))) {
      --lastDigit;
    }
    if (lastDigit == 0) {
      return raw;
    }

    std::string compact = raw.substr(0, lastDigit);
    while (!compact.empty() && isSpace(compact.back())) {
      compact.pop_back();
    }
    return compact.empty() ? raw : compact;
  }

  const char* statGlyph(SysmonStat stat) {
    switch (stat) {
    case SysmonStat::CpuUsage:
      return "cpu-usage";
    case SysmonStat::CpuTemp:
      return "cpu-temperature";
    case SysmonStat::CpuFreq:
      return "performance";
    case SysmonStat::GpuTemp:
      return "temperature";
    case SysmonStat::GpuUsage:
      return "gpu-usage";
    case SysmonStat::GpuVram:
    case SysmonStat::GpuVramUsed:
    case SysmonStat::RamUsed:
    case SysmonStat::RamPct:
      return "memory";
    case SysmonStat::SwapPct:
    case SysmonStat::DiskUsedPct:
    case SysmonStat::DiskUsed:
    case SysmonStat::DiskFreePct:
    case SysmonStat::DiskFree:
      return "storage";
    case SysmonStat::NetRx:
      return "download";
    case SysmonStat::NetTx:
      return "upload";
    }
    return "cpu-usage";
  }

  Readings::Readings(SystemMonitorService* monitor, const ConfigService& config, const SysmonWidgetOptions& options)
      : m_monitor(monitor), m_config(config), m_options(options),
        m_diskPath(FileUtils::expandUserPath(options.diskPath).string()) {
    if (m_monitor == nullptr) {
      return;
    }
    const auto stat = m_options.stat;
    if (stat == SysmonStat::CpuTemp) {
      m_monitor->retainCpuTemp();
    }
    if (stat == SysmonStat::GpuTemp) {
      m_monitor->retainGpuTemp();
    }
    if (stat == SysmonStat::GpuUsage) {
      m_monitor->retainGpuUsage();
    }
    if (isVramStat(stat)) {
      m_monitor->retainGpuVram();
    }
    if (isDiskStat(stat) && !m_diskPath.empty()) {
      m_monitor->retainDiskPath(m_diskPath);
    }
    if (m_options.splitsCores()) {
      m_monitor->retainCpuCores();
    }
  }

  Readings::~Readings() {
    if (m_monitor == nullptr) {
      return;
    }
    const auto stat = m_options.stat;
    if (stat == SysmonStat::CpuTemp) {
      m_monitor->releaseCpuTemp();
    }
    if (stat == SysmonStat::GpuTemp) {
      m_monitor->releaseGpuTemp();
    }
    if (stat == SysmonStat::GpuUsage) {
      m_monitor->releaseGpuUsage();
    }
    if (isVramStat(stat)) {
      m_monitor->releaseGpuVram();
    }
    if (isDiskStat(stat) && !m_diskPath.empty()) {
      m_monitor->releaseDiskPath(m_diskPath);
    }
    if (m_options.splitsCores()) {
      m_monitor->releaseCpuCores();
    }
  }

  bool Readings::running() const { return m_monitor != nullptr && m_monitor->isRunning(); }

  std::chrono::steady_clock::time_point Readings::sampledAt() const { return m_monitor->latest().sampledAt; }

  std::chrono::steady_clock::duration Readings::sampleInterval() const { return m_monitor->historySampleInterval(); }

  std::vector<double> Readings::coreUsage() const { return m_monitor->latest().cpuCoreUsagePercent; }

  std::string Readings::text() const {
    return running() ? format(m_options.stat, m_monitor->latest()).value_or("--") : "--";
  }

  double Readings::highlight() const { return highlight(gradientValue()); }

  double Readings::highlight(double value) const {
    const auto [activity, critical] = thresholds();
    return gradientFactor(value, activity, critical);
  }

  double Readings::fraction() {
    if (!running()) {
      return 0.0;
    }
    if (isDiskStat(m_options.stat)) {
      return diskFraction(m_monitor->diskUsagePercent(m_diskPath));
    }
    return std::clamp(fraction(m_monitor->latest()), 0.0, 1.0);
  }

  std::vector<float> Readings::history(int samples) {
    std::vector<float> data;
    if (isDiskStat(m_options.stat)) {
      data = m_monitor->diskHistory(m_diskPath, samples);
      for (float& sample : data) {
        sample = static_cast<float>(diskFraction(sample));
      }
      return data;
    }
    const auto stats = m_monitor->history(samples);
    data.reserve(stats.size());
    for (const auto& sample : stats) {
      data.push_back(static_cast<float>(std::clamp(fraction(sample), 0.0, 1.0)));
    }
    return data;
  }

  std::vector<TooltipRow> Readings::tooltipRows(const std::string& currentText) const {
    std::vector<TooltipRow> rows;
    rows.push_back({statDisplayName(m_options.stat), currentText});

    if (!running()) {
      return rows;
    }

    const SystemStats stats = m_monitor->latest();
    for (const SysmonStat stat : kTooltipStats) {
      if (stat == m_options.stat || !available(stat, stats)) {
        continue;
      }
      if (auto value = format(stat, stats); value.has_value()) {
        rows.push_back({statDisplayName(stat), std::move(*value)});
      }
    }

    return rows;
  }

  std::pair<double, double> Readings::thresholds() const {
    const auto& monitorConfig = m_config.config().system.monitor;
    switch (m_options.stat) {
    case SysmonStat::CpuUsage:
      return {monitorConfig.cpuUsageActivityThreshold, monitorConfig.cpuUsageCriticalThreshold};
    case SysmonStat::CpuTemp:
      return {monitorConfig.cpuTempActivityThreshold, monitorConfig.cpuTempCriticalThreshold};
    case SysmonStat::CpuFreq:
      return {monitorConfig.cpuFreqActivityThreshold, monitorConfig.cpuFreqCriticalThreshold};
    case SysmonStat::GpuTemp:
      return {monitorConfig.gpuTempActivityThreshold, monitorConfig.gpuTempCriticalThreshold};
    case SysmonStat::GpuUsage:
      return {monitorConfig.gpuUsageActivityThreshold, monitorConfig.gpuUsageCriticalThreshold};
    case SysmonStat::GpuVram:
    case SysmonStat::GpuVramUsed:
      return {monitorConfig.gpuVramActivityThreshold, monitorConfig.gpuVramCriticalThreshold};
    case SysmonStat::RamUsed:
    case SysmonStat::RamPct:
      return {monitorConfig.ramPctActivityThreshold, monitorConfig.ramPctCriticalThreshold};
    case SysmonStat::SwapPct:
      return {monitorConfig.swapPctActivityThreshold, monitorConfig.swapPctCriticalThreshold};
    case SysmonStat::DiskUsedPct:
      return {monitorConfig.diskUsedPctActivityThreshold, monitorConfig.diskUsedPctCriticalThreshold};
    case SysmonStat::DiskUsed:
      return {monitorConfig.diskUsedActivityThreshold, monitorConfig.diskUsedCriticalThreshold};
    case SysmonStat::DiskFreePct:
      return {monitorConfig.diskFreePctActivityThreshold, monitorConfig.diskFreePctCriticalThreshold};
    case SysmonStat::DiskFree:
      return {monitorConfig.diskFreeActivityThreshold, monitorConfig.diskFreeCriticalThreshold};
    case SysmonStat::NetRx:
      return {monitorConfig.netRxActivityThreshold, monitorConfig.netRxCriticalThreshold};
    case SysmonStat::NetTx:
      return {monitorConfig.netTxActivityThreshold, monitorConfig.netTxCriticalThreshold};
    }
    return {monitorConfig.cpuUsageActivityThreshold, monitorConfig.cpuUsageCriticalThreshold};
  }

  // In the unit of the thresholds.
  double Readings::gradientValue() const {
    if (!running()) {
      return 0.0;
    }

    const auto stats = m_monitor->latest();
    switch (m_options.stat) {
    case SysmonStat::CpuUsage:
      return std::max(stats.cpuUsagePercent, 0.0);
    case SysmonStat::CpuTemp:
      return stats.cpuTempAvailable ? stats.cpuTempC.value_or(0.0) : 0.0;
    case SysmonStat::CpuFreq:
      return stats.cpuFreqAvailable ? stats.cpuFreqMhz / 1000.0 : 0.0;
    case SysmonStat::GpuTemp:
      return stats.gpuTempC.value_or(0.0);
    case SysmonStat::GpuUsage:
      return stats.gpuUsagePercent.value_or(0.0);
    case SysmonStat::GpuVram:
    case SysmonStat::GpuVramUsed:
      return vramPercent(stats).value_or(0.0);
    case SysmonStat::RamUsed:
    case SysmonStat::RamPct:
      return std::max(stats.ramUsagePercent, 0.0);
    case SysmonStat::SwapPct:
      return swapPercent(stats).value_or(0.0);
    case SysmonStat::NetRx:
      return std::max(rxBytesPerSec(stats) / kBytesPerMb, 0.0);
    case SysmonStat::NetTx:
      return std::max(txBytesPerSec(stats) / kBytesPerMb, 0.0);
    case SysmonStat::DiskUsedPct:
    case SysmonStat::DiskUsed:
      return std::max(static_cast<double>(m_monitor->diskUsagePercent(m_diskPath)), 0.0);
    case SysmonStat::DiskFreePct:
    case SysmonStat::DiskFree:
      return 100.0 - std::max(static_cast<double>(m_monitor->diskUsagePercent(m_diskPath)), 0.0);
    }
    return 0.0;
  }

  double Readings::diskFraction(double usedPercent) const {
    const bool free = m_options.stat == SysmonStat::DiskFreePct || m_options.stat == SysmonStat::DiskFree;
    return std::clamp((free ? 100.0 - usedPercent : usedPercent) / 100.0, 0.0, 1.0);
  }

  double Readings::fraction(const SystemStats& stats) {
    const auto temperature = [this](std::optional<double> degrees) {
      if (!degrees.has_value()) {
        return 0.0;
      }
      m_rangeMin = std::min(m_rangeMin, *degrees);
      m_rangeMax = std::max(m_rangeMax, *degrees);
      const double range = m_rangeMax - m_rangeMin;
      return range > 0.0 ? std::clamp((*degrees - m_rangeMin) / range, 0.0, 1.0) : 0.5;
    };
    const auto throughput = [this](double bytesPerSec) {
      m_rangeMax = std::max(m_rangeMax, bytesPerSec);
      return std::clamp(bytesPerSec / m_rangeMax, 0.0, 1.0);
    };

    switch (m_options.stat) {
    case SysmonStat::CpuUsage:
      return stats.cpuUsagePercent / 100.0;
    case SysmonStat::CpuTemp:
      return temperature(stats.cpuTempAvailable ? stats.cpuTempC : std::nullopt);
    case SysmonStat::CpuFreq: {
      const double maxF = stats.cpuMaxFreqMhz.value_or(0.0);
      return stats.cpuFreqAvailable ? stats.cpuFreqMhz / (maxF > 0.0 ? maxF : kFreqFallbackCeilingMhz) : 0.0;
    }
    case SysmonStat::GpuTemp:
      return temperature(stats.gpuTempC);
    case SysmonStat::GpuUsage:
      return stats.gpuUsagePercent.value_or(0.0) / 100.0;
    case SysmonStat::GpuVram:
    case SysmonStat::GpuVramUsed:
      return vramPercent(stats).value_or(0.0) / 100.0;
    case SysmonStat::RamUsed:
      return stats.ramTotalMb > 0 ? static_cast<double>(stats.ramUsedMb) / static_cast<double>(stats.ramTotalMb) : 0.0;
    case SysmonStat::RamPct:
      return stats.ramUsagePercent / 100.0;
    case SysmonStat::SwapPct:
      return swapPercent(stats).value_or(0.0) / 100.0;
    case SysmonStat::NetRx:
      return throughput(rxBytesPerSec(stats));
    case SysmonStat::NetTx:
      return throughput(txBytesPerSec(stats));
    case SysmonStat::DiskUsedPct:
    case SysmonStat::DiskUsed:
    case SysmonStat::DiskFreePct:
    case SysmonStat::DiskFree:
      return 0.0; // disks are not part of SystemStats
    }
    return 0.0;
  }

  double Readings::rxBytesPerSec(const SystemStats& stats) const {
    if (m_options.networkInterface.empty()) {
      return stats.netRxBytesPerSec;
    }
    const auto it = stats.netThroughputByInterface.find(m_options.networkInterface);
    return it != stats.netThroughputByInterface.end() ? it->second.rxBytesPerSec : 0.0;
  }

  double Readings::txBytesPerSec(const SystemStats& stats) const {
    if (m_options.networkInterface.empty()) {
      return stats.netTxBytesPerSec;
    }
    const auto it = stats.netThroughputByInterface.find(m_options.networkInterface);
    return it != stats.netThroughputByInterface.end() ? it->second.txBytesPerSec : 0.0;
  }

  FormatUnits::ByteRateLabelStyle Readings::speedLabelStyle() const {
    return m_options.networkSpeedCompact ? FormatUnits::ByteRateLabelStyle::Compact
                                         : FormatUnits::ByteRateLabelStyle::Full;
  }

  std::optional<std::string> Readings::format(SysmonStat stat, const SystemStats& stats) const {
    switch (stat) {
    case SysmonStat::CpuUsage:
      return std::format("{:.0F}%", stats.cpuUsagePercent);

    case SysmonStat::CpuTemp:
      if (stats.cpuTempAvailable && stats.cpuTempC.has_value()) {
        return std::format("{:.0F}°C", *stats.cpuTempC);
      }
      return std::nullopt;
    case SysmonStat::CpuFreq:
      if (stats.cpuFreqAvailable) {
        return std::format("{:.1f} GHz", stats.cpuFreqMhz / 1000.0);
      }
      return std::nullopt;
    case SysmonStat::GpuTemp:
      if (stats.gpuTempC.has_value()) {
        return std::format("{:.0F}°C", *stats.gpuTempC);
      }
      return std::nullopt;

    case SysmonStat::GpuUsage:
      return formatPercent(stats.gpuUsagePercent);

    case SysmonStat::GpuVram:
      return formatPercent(vramPercent(stats));

    case SysmonStat::GpuVramUsed:
      if (stats.gpuVramUsedBytes.has_value()) {
        return FormatUnits::formatBinaryBytesAsGib(*stats.gpuVramUsedBytes);
      }
      return std::nullopt;

    case SysmonStat::RamUsed:
      return FormatUnits::formatBinaryMib(stats.ramUsedMb);

    case SysmonStat::RamPct:
      return std::format("{:.0F}%", stats.ramUsagePercent);

    case SysmonStat::SwapPct:
      return formatPercent(swapPercent(stats));

    case SysmonStat::NetRx:
      return FormatUnits::formatDecimalBytesPerSecond(
          rxBytesPerSec(stats), m_options.networkSpeedUnit, speedLabelStyle(), m_options.networkSpeedDecimalPlaces
      );

    case SysmonStat::NetTx:
      return FormatUnits::formatDecimalBytesPerSecond(
          txBytesPerSec(stats), m_options.networkSpeedUnit, speedLabelStyle(), m_options.networkSpeedDecimalPlaces
      );

    case SysmonStat::DiskUsedPct:
      return std::format("{:.0F}%", m_monitor->diskUsagePercent(m_diskPath));
    case SysmonStat::DiskUsed: {
      const auto total = m_monitor->diskTotalBytes(m_diskPath);
      const auto free = m_monitor->diskFreeBytes(m_diskPath);
      if (total == 0) {
        return std::nullopt;
      }
      return FormatUnits::formatBinaryBytesAsGib(total - free);
    }
    case SysmonStat::DiskFreePct:
      return std::format("{:.0F}%", 100.0 - m_monitor->diskUsagePercent(m_diskPath));
    case SysmonStat::DiskFree: {
      const auto avail = m_monitor->diskAvailBytes(m_diskPath);
      if (avail == 0) {
        return std::nullopt;
      }
      return FormatUnits::formatBinaryBytesAsGib(avail);
    }
    }

    return std::nullopt;
  }

  bool Readings::available(SysmonStat stat, const SystemStats& stats) const {
    const auto& monitorConfig = m_config.config().system.monitor;
    const bool sampled = stats.sampledAt != std::chrono::steady_clock::time_point{};

    switch (stat) {
    case SysmonStat::CpuUsage:
      return monitorConfig.cpuPollSeconds > 0.0F && sampled;
    case SysmonStat::CpuTemp:
      return monitorConfig.cpuPollSeconds > 0.0F && stats.cpuTempAvailable && stats.cpuTempC.has_value();
    case SysmonStat::CpuFreq:
      return monitorConfig.cpuPollSeconds > 0.0F && stats.cpuFreqAvailable;
    case SysmonStat::GpuTemp:
      return monitorConfig.gpuPollSeconds > 0.0F && stats.gpuTempC.has_value();
    case SysmonStat::GpuUsage:
      return monitorConfig.gpuPollSeconds > 0.0F && stats.gpuUsagePercent.has_value();
    case SysmonStat::GpuVram:
    case SysmonStat::GpuVramUsed:
      return monitorConfig.gpuPollSeconds > 0.0F
          && stats.gpuVramUsedBytes.has_value()
          && stats.gpuVramTotalBytes.has_value()
          && *stats.gpuVramTotalBytes > 0;
    case SysmonStat::RamUsed:
    case SysmonStat::RamPct:
      return monitorConfig.memoryPollSeconds > 0.0F && stats.ramTotalMb > 0;
    case SysmonStat::SwapPct:
      return monitorConfig.diskPollSeconds > 0.0F && stats.swapTotalMb > 0;
    case SysmonStat::DiskUsedPct:
    case SysmonStat::DiskUsed:
    case SysmonStat::DiskFreePct:
    case SysmonStat::DiskFree:
      return monitorConfig.diskPollSeconds > 0.0F
          && !m_diskPath.empty()
          && !m_monitor->diskHistory(m_diskPath, 1).empty();
    case SysmonStat::NetRx:
    case SysmonStat::NetTx:
      return monitorConfig.networkPollSeconds > 0.0F
          && sampled
          && (m_options.networkInterface.empty()
              || stats.netThroughputByInterface.contains(m_options.networkInterface));
    }

    return false;
  }
} // namespace shell::sysmon
