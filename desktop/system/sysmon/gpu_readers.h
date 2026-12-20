#pragma once

#include "system/intel_gpu.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace sysmon {

  struct TempSensorReading {
    double tempC = 0.0;
    int score = -1;
    std::string source;
    bool isNvidia = false;
  };

  struct GpuUsageReading {
    double percent = 0.0;
    std::string source;
  };

  struct GpuVramReading {
    std::uint64_t usedBytes = 0;
    std::uint64_t totalBytes = 0;
    std::string source;
    bool isNvidia = false;
  };

  inline bool hasUsableVram(const GpuVramReading& reading) noexcept {
    return reading.totalBytes > 0 && reading.usedBytes <= reading.totalBytes;
  }

  class AmdRsmiReader {
  public:
    ~AmdRsmiReader();

    [[nodiscard]] bool ready();
    std::optional<TempSensorReading> readTempSensor();
    std::optional<GpuUsageReading> readUsage();

  private:
    enum class State { Uninitialized, Unavailable, Ready };

    struct Version {
      std::uint32_t major = 0;
      std::uint32_t minor = 0;
      std::uint32_t patch = 0;
      const char* build = nullptr;
    };
    struct FrequenciesV5 {
      std::uint32_t numSupported = 0;
      std::uint32_t current = 0;
      std::uint64_t frequency[32]{};
    };
    struct FrequenciesV6 {
      bool hasDeepSleep = false;
      std::uint32_t numSupported = 0;
      std::uint32_t current = 0;
      std::uint64_t frequency[33]{};
    };

    using Return = int;
    using InitFn = Return (*)(std::uint64_t);
    using ShutdownFn = Return (*)();
    using VersionGetFn = Return (*)(Version*);
    using NumMonitorDevicesFn = Return (*)(std::uint32_t*);
    using DevNameGetFn = Return (*)(std::uint32_t, char*, std::size_t);
    using DevPowerCapGetFn = Return (*)(std::uint32_t, std::uint32_t, std::uint64_t*);
    using DevTempMetricGetFn = Return (*)(std::uint32_t, std::uint32_t, int, std::int64_t*);
    using DevBusyPercentGetFn = Return (*)(std::uint32_t, std::uint32_t*);
    using DevMemoryBusyPercentGetFn = Return (*)(std::uint32_t, std::uint32_t*);
    using DevGpuClockFreqGetV5Fn = Return (*)(std::uint32_t, int, FrequenciesV5*);
    using DevGpuClockFreqGetV6Fn = Return (*)(std::uint32_t, int, FrequenciesV6*);
    using DevPowerAverageGetFn = Return (*)(std::uint32_t, std::uint32_t, std::uint64_t*);
    using DevMemoryTotalGetFn = Return (*)(std::uint32_t, int, std::uint64_t*);
    using DevMemoryUsageGetFn = Return (*)(std::uint32_t, int, std::uint64_t*);
    using DevPciThroughputGetFn = Return (*)(std::uint32_t, std::uint64_t*, std::uint64_t*, std::uint64_t*);

    [[nodiscard]] bool ensureReady();
    bool failInit();
    void close();

    State m_state = State::Uninitialized;
    void* m_library = nullptr;
    bool m_rsmiInitialized = false;
    std::uint32_t m_deviceCount = 0;
    InitFn m_init = nullptr;
    ShutdownFn m_shutdown = nullptr;
    VersionGetFn m_versionGet = nullptr;
    NumMonitorDevicesFn m_numMonitorDevices = nullptr;
    DevNameGetFn m_nameGet = nullptr;
    DevPowerCapGetFn m_powerCapGet = nullptr;
    DevTempMetricGetFn m_tempMetricGet = nullptr;
    DevBusyPercentGetFn m_busyPercentGet = nullptr;
    DevMemoryBusyPercentGetFn m_memoryBusyPercentGet = nullptr;
    DevGpuClockFreqGetV5Fn m_gpuClockFreqGetV5 = nullptr;
    DevGpuClockFreqGetV6Fn m_gpuClockFreqGetV6 = nullptr;
    DevPowerAverageGetFn m_powerAverageGet = nullptr;
    DevMemoryTotalGetFn m_memoryTotalGet = nullptr;
    DevMemoryUsageGetFn m_memoryUsageGet = nullptr;
    DevPciThroughputGetFn m_pciThroughputGet = nullptr;
  };

  class NvidiaNvmlReader {
  public:
    ~NvidiaNvmlReader();

    std::optional<TempSensorReading> readGpuTempSensor();
    std::optional<double> readGpuUsagePercent();
    std::optional<GpuVramReading> readGpuVram();

  private:
    using Device = struct nvmlDevice_st*;
    using Return = int;
    struct Usage {
      unsigned int gpu = 0;
      unsigned int memory = 0;
    };
    struct Memory {
      unsigned long long total = 0;
      unsigned long long free = 0;
      unsigned long long used = 0;
    };
    struct DeviceRef {
      unsigned int index = 0;
      Device handle = nullptr;
    };
    enum class State { Uninitialized, Unavailable, Ready };

    using InitFn = Return (*)();
    using ShutdownFn = Return (*)();
    using DeviceGetCountFn = Return (*)(unsigned int*);
    using DeviceGetHandleByIndexFn = Return (*)(unsigned int, Device*);
    using DeviceGetTemperatureFn = Return (*)(Device, unsigned int, unsigned int*);
    using DeviceGetUsageRatesFn = Return (*)(Device, Usage*);
    using DeviceGetMemoryInfoFn = Return (*)(Device, Memory*);

    [[nodiscard]] bool ensureReady();
    void close();

    State m_state = State::Uninitialized;
    void* m_library = nullptr;
    bool m_nvmlInitialized = false;
    std::vector<DeviceRef> m_devices;
    InitFn m_init = nullptr;
    ShutdownFn m_shutdown = nullptr;
    DeviceGetCountFn m_getCount = nullptr;
    DeviceGetHandleByIndexFn m_getHandle = nullptr;
    DeviceGetTemperatureFn m_getTemperature = nullptr;
    DeviceGetUsageRatesFn m_getUsageRates = nullptr;
    DeviceGetMemoryInfoFn m_getMemoryInfo = nullptr;
  };

  // Intel exposes no device-wide busy counter, so usage is summed from each DRM client's fdinfo and
  // needs the previous scan kept between polls.
  class IntelGpuReader {
  public:
    IntelGpuReader();

    bool ready() const { return !m_devices.empty(); }
    // The first scan only baselines the counters, so name the source before it can report a value.
    std::string usageSource() const;
    std::optional<pollen::desktop::system::intel_gpu::UsageReading> readUsage();
    std::optional<pollen::desktop::system::intel_gpu::VramReading> readVram() const;

  private:
    std::vector<pollen::desktop::system::intel_gpu::Device> m_devices;
    std::unordered_map<std::string, pollen::desktop::system::intel_gpu::UsageSampler> m_samplers;
  };

} // namespace sysmon
