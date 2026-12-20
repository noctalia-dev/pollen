#pragma once

#include "system/sysmon_threshold_profile.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct SystemConfig {
  struct MonitorConfig {
    // A poll value of 0 disables that metric entirely (no sampling, no wakeups);
    // any non-zero value is clamped to [kMinPollSeconds, kMaxPollSeconds].
    static constexpr float kDisabledPollSeconds = 0.0F;
    static constexpr float kMinPollSeconds = 1.0F;
    static constexpr float kMaxPollSeconds = 120.0F;

    bool enabled = true;
    std::string cpuTempSensorPath;
    float cpuPollSeconds = 2.0F;
    // GPU probes only run while something displays a GPU stat (SystemMonitorService retain counts),
    // so an idle machine never wakes a discrete GPU. Set to 0 to stop probing it entirely.
    float gpuPollSeconds = 5.0F;
    float memoryPollSeconds = 2.0F;
    float networkPollSeconds = 3.0F;
    float diskPollSeconds = 10.0F;
    double cpuUsageActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::CpuUsage).activityDefault;
    double cpuUsageCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::CpuUsage).criticalDefault;
    double cpuTempActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::CpuTemp).activityDefault;
    double cpuTempCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::CpuTemp).criticalDefault;
    double cpuFreqActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::CpuFreq).activityDefault;
    double cpuFreqCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::CpuFreq).criticalDefault;
    double gpuTempActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::GpuTemp).activityDefault;
    double gpuTempCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::GpuTemp).criticalDefault;
    double gpuUsageActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::GpuUsage).activityDefault;
    double gpuUsageCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::GpuUsage).criticalDefault;
    double gpuVramActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::GpuVram).activityDefault;
    double gpuVramCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::GpuVram).criticalDefault;
    double ramPctActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::RamPct).activityDefault;
    double ramPctCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::RamPct).criticalDefault;
    double swapPctActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::SwapPct).activityDefault;
    double swapPctCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::SwapPct).criticalDefault;
    double diskUsedPctActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::DiskUsedPct).activityDefault;
    double diskUsedPctCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::DiskUsedPct).criticalDefault;
    double diskUsedActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::DiskUsed).activityDefault;
    double diskUsedCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::DiskUsed).criticalDefault;
    double diskFreePctActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::DiskFreePct).activityDefault;
    double diskFreePctCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::DiskFreePct).criticalDefault;
    double diskFreeActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::DiskFree).activityDefault;
    double diskFreeCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::DiskFree).criticalDefault;
    double netRxActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::NetRx).activityDefault;
    double netRxCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::NetRx).criticalDefault;
    double netTxActivityThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::NetTx).activityDefault;
    double netTxCriticalThreshold =
        pollen::desktop::sysmon::thresholdProfile(pollen::desktop::sysmon::Stat::NetTx).criticalDefault;

    bool operator==(const MonitorConfig&) const = default;
  };

  MonitorConfig monitor;

  bool operator==(const SystemConfig&) const = default;
};
