#pragma once

#include "system/sysmon/gpu_readers.h"

#include <optional>
#include <string>

namespace sysmon {

  struct GpuHwmonProbe {
    std::optional<TempSensorReading> reading;
    bool foundNvidia = false;
  };

  bool isInactiveRuntimeStatus(const std::string& status);
  void mergeGpuVram(GpuVramReading& target, const GpuVramReading& source);

  std::optional<GpuUsageReading> readAmdGpuSysfsUsage();
  std::optional<TempSensorReading> readAmdGpuSysfsTempSensor();
  std::optional<GpuVramReading> readAmdGpuVram();
  GpuHwmonProbe readGpuHwmonTempSensor();

} // namespace sysmon
