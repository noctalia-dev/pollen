#include "system/sysmon/gpu_readers.h"

#include <algorithm>
#include <cstring>
#include <dlfcn.h>
#include <format>

namespace {

  constexpr int kNvmlSuccess = 0;
  constexpr unsigned int kNvmlTemperatureGpu = 0;

  constexpr int kRsmiSuccess = 0;
  constexpr std::uint32_t kRsmiTempTypeEdge = 0;
  constexpr int kRsmiTempCurrent = 0;
  constexpr int kRsmiTempMax = 1;
  constexpr std::size_t kRsmiDeviceNameBufferSize = 128;

  template <typename T> bool loadDlsymFunction(void* library, const char* name, T& out) {
    void* symbol = dlsym(library, name);
    if (symbol == nullptr) {
      return false;
    }
    std::memcpy(&out, &symbol, sizeof(out));
    return true;
  }

  template <typename T> bool loadDlsymFunction(void* library, const char* preferred, const char* fallback, T& out) {
    return loadDlsymFunction(library, preferred, out) || loadDlsymFunction(library, fallback, out);
  }

} // namespace

namespace sysmon {

  AmdRsmiReader::~AmdRsmiReader() { close(); }

  bool AmdRsmiReader::ready() { return ensureReady(); }

  std::optional<TempSensorReading> AmdRsmiReader::readTempSensor() {
    if (!ensureReady()) {
      return std::nullopt;
    }

    for (std::uint32_t i = 0; i < m_deviceCount; ++i) {
      std::int64_t temp = 0;
      if (m_tempMetricGet(i, kRsmiTempTypeEdge, kRsmiTempCurrent, &temp) != kRsmiSuccess || temp <= 0) {
        continue;
      }

      const double tempC = static_cast<double>(temp) / 1000.0;
      return TempSensorReading{
          .tempC = tempC,
          .score = 0,
          .source = m_deviceCount == 1 ? std::string{"rocm-smi"}
                                       : std::format("rocm-smi:device{}", static_cast<unsigned int>(i))
      };
    }

    return std::nullopt;
  }

  std::optional<GpuUsageReading> AmdRsmiReader::readUsage() {
    if (!ensureReady()) {
      return std::nullopt;
    }

    for (std::uint32_t i = 0; i < m_deviceCount; ++i) {
      std::uint32_t usage = 0;
      if (m_busyPercentGet(i, &usage) != kRsmiSuccess) {
        continue;
      }

      return GpuUsageReading{
          .percent = static_cast<double>(usage),
          .source = m_deviceCount == 1 ? std::string{"rocm-smi"}
                                       : std::format("rocm-smi:device{}", static_cast<unsigned int>(i)),
      };
    }

    return std::nullopt;
  }

  bool AmdRsmiReader::ensureReady() {
    if (m_state == State::Ready) {
      return true;
    }
    if (m_state == State::Unavailable) {
      return false;
    }

    constexpr const char* kLibraries[] = {
        "/opt/rocm/lib/librocm_smi64.so", "librocm_smi64.so",   "librocm_smi64.so.5",
        "librocm_smi64.so.1.0",           "librocm_smi64.so.6", "librocm_smi64.so.7",
    };

    for (const char* library : kLibraries) {
      m_library = dlopen(library, RTLD_LAZY);
      if (m_library != nullptr) {
        break;
      }
    }
    if (m_library == nullptr) {
      m_state = State::Unavailable;
      return false;
    }

    if (!loadDlsymFunction(m_library, "rsmi_init", m_init)
        || !loadDlsymFunction(m_library, "rsmi_shut_down", m_shutdown)
        || !loadDlsymFunction(m_library, "rsmi_version_get", m_versionGet)
        || !loadDlsymFunction(m_library, "rsmi_num_monitor_devices", m_numMonitorDevices)
        || !loadDlsymFunction(m_library, "rsmi_dev_name_get", m_nameGet)
        || !loadDlsymFunction(m_library, "rsmi_dev_power_cap_get", m_powerCapGet)
        || !loadDlsymFunction(m_library, "rsmi_dev_temp_metric_get", m_tempMetricGet)
        || !loadDlsymFunction(m_library, "rsmi_dev_busy_percent_get", m_busyPercentGet)
        || !loadDlsymFunction(m_library, "rsmi_dev_memory_busy_percent_get", m_memoryBusyPercentGet)
        || !loadDlsymFunction(m_library, "rsmi_dev_power_ave_get", m_powerAverageGet)
        || !loadDlsymFunction(m_library, "rsmi_dev_memory_total_get", m_memoryTotalGet)
        || !loadDlsymFunction(m_library, "rsmi_dev_memory_usage_get", m_memoryUsageGet)
        || !loadDlsymFunction(m_library, "rsmi_dev_pci_throughput_get", m_pciThroughputGet)) {
      return failInit();
    }

    if (m_init(0) != kRsmiSuccess) {
      return failInit();
    }
    m_rsmiInitialized = true;

    Version version;
    if (m_versionGet(&version) != kRsmiSuccess) {
      return failInit();
    }

    std::uint32_t effectiveMajor = version.major;
    if (version.major == 1) {
      const bool hasV6Symbol = dlsym(m_library, "rsmi_dev_activity_metric_get") != nullptr;
      dlerror();
      effectiveMajor = hasV6Symbol ? 6U : 5U;
    }

    if (effectiveMajor == 5) {
      if (!loadDlsymFunction(m_library, "rsmi_dev_gpu_clk_freq_get", m_gpuClockFreqGetV5)) {
        return failInit();
      }
    } else if (effectiveMajor == 6 || effectiveMajor == 7) {
      if (!loadDlsymFunction(m_library, "rsmi_dev_gpu_clk_freq_get", m_gpuClockFreqGetV6)) {
        return failInit();
      }
    } else {
      return failInit();
    }

    if (m_numMonitorDevices(&m_deviceCount) != kRsmiSuccess || m_deviceCount == 0) {
      return failInit();
    }

    for (std::uint32_t i = 0; i < m_deviceCount; ++i) {
      char name[kRsmiDeviceNameBufferSize]{};
      m_nameGet(i, name, kRsmiDeviceNameBufferSize);

      std::uint64_t maxPower = 0;
      m_powerCapGet(i, 0, &maxPower);

      std::int64_t tempMax = 0;
      m_tempMetricGet(i, kRsmiTempTypeEdge, kRsmiTempMax, &tempMax);
    }

    m_state = State::Ready;
    return true;
  }

  bool AmdRsmiReader::failInit() {
    close();
    m_state = State::Unavailable;
    return false;
  }

  void AmdRsmiReader::close() {
    if (m_rsmiInitialized && m_shutdown != nullptr) {
      m_shutdown();
    }
    m_rsmiInitialized = false;
    m_deviceCount = 0;

    if (m_library != nullptr) {
      dlclose(m_library);
      m_library = nullptr;
    }
  }

  NvidiaNvmlReader::~NvidiaNvmlReader() { close(); }

  std::optional<TempSensorReading> NvidiaNvmlReader::readGpuTempSensor() {
    if (!ensureReady() || m_devices.empty()) {
      return std::nullopt;
    }

    std::optional<double> bestTemp;
    unsigned int bestIndex = 0;
    for (const auto& device : m_devices) {
      unsigned int tempC = 0;
      if (m_getTemperature(device.handle, kNvmlTemperatureGpu, &tempC) != kNvmlSuccess || tempC == 0) {
        continue;
      }
      if (!bestTemp.has_value() || static_cast<double>(tempC) > *bestTemp) {
        bestTemp = static_cast<double>(tempC);
        bestIndex = device.index;
      }
    }

    if (!bestTemp.has_value()) {
      return std::nullopt;
    }

    const std::string source = m_devices.size() == 1 ? std::string{"nvml"} : std::format("nvml:device{}", bestIndex);
    return TempSensorReading{.tempC = *bestTemp, .score = 0, .source = source, .isNvidia = true};
  }

  std::optional<double> NvidiaNvmlReader::readGpuUsagePercent() {
    if (!ensureReady() || m_devices.empty()) {
      return std::nullopt;
    }

    double totalUsage = 0.0;
    std::size_t sampledDevices = 0;
    for (const auto& device : m_devices) {
      Usage usage{};
      if (m_getUsageRates == nullptr || m_getUsageRates(device.handle, &usage) != kNvmlSuccess || usage.gpu > 100U) {
        continue;
      }
      totalUsage += static_cast<double>(usage.gpu);
      ++sampledDevices;
    }

    if (sampledDevices == 0) {
      return std::nullopt;
    }

    return totalUsage / static_cast<double>(sampledDevices);
  }

  std::optional<GpuVramReading> NvidiaNvmlReader::readGpuVram() {
    if (!ensureReady() || m_devices.empty()) {
      return std::nullopt;
    }

    GpuVramReading total{
        .source = m_devices.size() == 1 ? std::string{"nvml"} : std::format("nvml ({} devices)", m_devices.size()),
        .isNvidia = true
    };
    for (const auto& device : m_devices) {
      Memory memory{};
      if (m_getMemoryInfo(device.handle, &memory) != kNvmlSuccess || memory.total == 0 || memory.used > memory.total) {
        continue;
      }
      total.usedBytes += static_cast<std::uint64_t>(memory.used);
      total.totalBytes += static_cast<std::uint64_t>(memory.total);
    }

    return hasUsableVram(total) ? std::optional<GpuVramReading>{total} : std::nullopt;
  }

  bool NvidiaNvmlReader::ensureReady() {
    if (m_state == State::Ready) {
      return true;
    }
    if (m_state == State::Unavailable) {
      return false;
    }

    m_library = dlopen("libnvidia-ml.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (m_library == nullptr) {
      m_state = State::Unavailable;
      return false;
    }

    if (!loadDlsymFunction(m_library, "nvmlInit_v2", "nvmlInit", m_init)
        || !loadDlsymFunction(m_library, "nvmlShutdown", m_shutdown)
        || !loadDlsymFunction(m_library, "nvmlDeviceGetCount_v2", "nvmlDeviceGetCount", m_getCount)
        || !loadDlsymFunction(m_library, "nvmlDeviceGetHandleByIndex_v2", "nvmlDeviceGetHandleByIndex", m_getHandle)
        || !loadDlsymFunction(m_library, "nvmlDeviceGetTemperature", m_getTemperature)
        || !loadDlsymFunction(m_library, "nvmlDeviceGetUtilizationRates", m_getUsageRates)
        || !loadDlsymFunction(m_library, "nvmlDeviceGetMemoryInfo", m_getMemoryInfo)) {
      close();
      m_state = State::Unavailable;
      return false;
    }

    if (m_init() != kNvmlSuccess) {
      close();
      m_state = State::Unavailable;
      return false;
    }
    m_nvmlInitialized = true;

    unsigned int count = 0;
    if (m_getCount(&count) != kNvmlSuccess) {
      close();
      m_state = State::Unavailable;
      return false;
    }

    m_devices.reserve(count);
    for (unsigned int i = 0; i < count; ++i) {
      Device device = nullptr;
      if (m_getHandle(i, &device) == kNvmlSuccess && device != nullptr) {
        m_devices.push_back({.index = i, .handle = device});
      }
    }

    m_state = State::Ready;
    return true;
  }

  void NvidiaNvmlReader::close() {
    m_devices.clear();

    if (m_nvmlInitialized && m_shutdown != nullptr) {
      m_shutdown();
    }
    m_nvmlInitialized = false;

    if (m_library != nullptr) {
      dlclose(m_library);
      m_library = nullptr;
    }
  }

  IntelGpuReader::IntelGpuReader() {
    m_devices = pollen::desktop::system::intel_gpu::findDevices();
    // A discrete card is the one that reports VRAM; order it ahead of an integrated GPU so the
    // stats describe the card the user cares about.
    std::ranges::stable_partition(m_devices, [](const pollen::desktop::system::intel_gpu::Device& device) {
      return pollen::desktop::system::intel_gpu::readVram(device).has_value();
    });
  }

  std::string IntelGpuReader::usageSource() const {
    return m_devices.empty() ? std::string{} : pollen::desktop::system::intel_gpu::usageSource(m_devices.front());
  }

  std::optional<pollen::desktop::system::intel_gpu::UsageReading> IntelGpuReader::readUsage() {
    for (const auto& device : m_devices) {
      if (const auto reading = m_samplers[device.pciSlot].sample(device); reading.has_value()) {
        return reading;
      }
    }
    return std::nullopt;
  }

  std::optional<pollen::desktop::system::intel_gpu::VramReading> IntelGpuReader::readVram() const {
    for (const auto& device : m_devices) {
      if (const auto reading = pollen::desktop::system::intel_gpu::readVram(device); reading.has_value()) {
        return reading;
      }
    }
    return std::nullopt;
  }

} // namespace sysmon
