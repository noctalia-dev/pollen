#include "system/system_monitor_service.h"

#include "core/log.h"
#include "system/cpu_freq.h"
#include "system/cpu_stat.h"
#include "system/cpu_temp_sensor.h"
#include "system/format_units.h"
#include "system/intel_gpu.h"
#include "system/sysmon/gpu_readers.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/statvfs.h>
#include <unordered_map>
#include <vector>

namespace {

  SystemStats makeInitialHistoryStats() {
    SystemStats stats;
    stats.cpuTempC = 40.0;
    return stats;
  }

  template <typename T, std::size_t N>
  std::vector<T> historyWindowFromRing(const std::array<T, N>& ring, int head, int windowSize) {
    if (windowSize <= 0) {
      return {};
    }

    const int ringSize = static_cast<int>(N);
    const int clampedWindow = std::min(windowSize, ringSize);
    std::vector<T> result;
    result.reserve(static_cast<std::size_t>(clampedWindow));
    const int start = (head - clampedWindow + ringSize) % ringSize;
    for (int i = 0; i < clampedWindow; ++i) {
      const int idx = (start + i) % ringSize;
      result.push_back(ring[static_cast<std::size_t>(idx)]);
    }
    return result;
  }

  std::optional<double> readTempInputCelsius(const std::filesystem::path& path) {
    std::ifstream file{path};
    if (!file.is_open()) {
      return std::nullopt;
    }

    long long raw = 0;
    file >> raw;
    if (file.fail() || raw <= 0) {
      return std::nullopt;
    }

    // Most Linux temp files are millidegrees Celsius.
    if (raw >= 1000) {
      return static_cast<double>(raw) / 1000.0;
    }
    return static_cast<double>(raw);
  }

  std::optional<std::uint64_t> readUint64File(const std::filesystem::path& path) {
    std::ifstream file{path};
    if (!file.is_open()) {
      return std::nullopt;
    }

    std::uint64_t value = 0;
    file >> value;
    if (file.fail()) {
      return std::nullopt;
    }
    return value;
  }

  using sysmon::GpuVramReading;
  using sysmon::hasUsableVram;
  using sysmon::TempSensorReading;
  using SysfsGpuUsageReading = sysmon::GpuUsageReading;

  struct GpuHwmonProbe {
    std::optional<TempSensorReading> reading;
    bool foundNvidia = false;
  };

  struct AmdGpuSysfsDevice {
    std::filesystem::path devicePath;
    std::filesystem::path hwmonPath;
    bool hasBusy = false;
    bool hasTemp = false;
    bool hasVram = false;
  };

  // 0 disables a metric; any other value is clamped to the supported poll range.
  float clampPollSeconds(float seconds) noexcept {
    if (seconds <= 0.0F) {
      return SystemConfig::MonitorConfig::kDisabledPollSeconds;
    }
    return std::clamp(
        seconds, SystemConfig::MonitorConfig::kMinPollSeconds, SystemConfig::MonitorConfig::kMaxPollSeconds
    );
  }

  // Graph history snapshots and scroll timing follow the fastest enabled metric poll so users
  // only configure how often each stat is read, not a separate graph-only cadence. Disabled
  // metrics (0) are ignored; if every metric is disabled the history is disabled too.
  float effectiveHistoryPollSeconds(const SystemConfig::MonitorConfig& config) noexcept {
    float fastest = SystemConfig::MonitorConfig::kDisabledPollSeconds;
    for (const float seconds :
         {config.cpuPollSeconds, config.gpuPollSeconds, config.memoryPollSeconds, config.networkPollSeconds,
          config.diskPollSeconds}) {
      if (seconds <= 0.0F) {
        continue;
      }
      if (fastest <= 0.0F || seconds < fastest) {
        fastest = seconds;
      }
    }
    return fastest;
  }

  // Tunnels, bridges and VLANs have no device link; their traffic also crosses a physical interface.
  bool isPhysicalInterface(const std::string& iface) {
    std::error_code ec;
    return std::filesystem::exists(std::filesystem::path{"/sys/class/net"} / iface / "device", ec);
  }

  double netRxFromStats(const SystemStats& stats, std::string_view interfaceName) {
    if (interfaceName.empty()) {
      return stats.netRxBytesPerSec;
    }
    if (const auto it = stats.netThroughputByInterface.find(std::string(interfaceName));
        it != stats.netThroughputByInterface.end()) {
      return it->second.rxBytesPerSec;
    }
    return 0.0;
  }

  double netTxFromStats(const SystemStats& stats, std::string_view interfaceName) {
    if (interfaceName.empty()) {
      return stats.netTxBytesPerSec;
    }
    if (const auto it = stats.netThroughputByInterface.find(std::string(interfaceName));
        it != stats.netThroughputByInterface.end()) {
      return it->second.txBytesPerSec;
    }
    return 0.0;
  }

  SystemConfig::MonitorConfig sanitizeMonitorConfig(SystemConfig::MonitorConfig config) {
    config.cpuPollSeconds = clampPollSeconds(config.cpuPollSeconds);
    config.gpuPollSeconds = clampPollSeconds(config.gpuPollSeconds);
    config.memoryPollSeconds = clampPollSeconds(config.memoryPollSeconds);
    config.networkPollSeconds = clampPollSeconds(config.networkPollSeconds);
    config.diskPollSeconds = clampPollSeconds(config.diskPollSeconds);
    return config;
  }

  std::chrono::steady_clock::duration pollDuration(float seconds) {
    return std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(seconds));
  }

  void mergeGpuVram(GpuVramReading& target, const GpuVramReading& source) {
    if (!hasUsableVram(source)) {
      return;
    }
    target.usedBytes += source.usedBytes;
    target.totalBytes += source.totalBytes;
    if (target.source.empty()) {
      target.source = source.source;
    } else if (!source.source.empty()) {
      target.source += " + " + source.source;
    }
    target.isNvidia = target.isNvidia || source.isNvidia;
  }

  std::string formatHwmonTempSource(
      const std::string& hwmonName, const std::string& label, const std::filesystem::path& inputPath
  ) {
    const std::string name = hwmonName.empty() ? "unknown" : hwmonName;
    if (label.empty()) {
      return std::format("hwmon:{} {}", name, inputPath.string());
    }
    return std::format("hwmon:{} label=\"{}\" {}", name, label, inputPath.string());
  }

  bool isBetterHwmonSensor(int score, double tempC, int bestScore, const std::optional<double>& bestTemp) {
    return score > bestScore || (score == bestScore && (!bestTemp.has_value() || tempC > *bestTemp));
  }

  int scoreGpuHwmonSensor(const std::string& hwmonName, const std::string& label) {
    const std::string name = StringUtils::toLower(hwmonName);
    const std::string lbl = StringUtils::toLower(label);

    int score = 0;
    if (name == "amdgpu" || name.contains("nvidia") || name == "i915" || name == "xe") {
      score += 20;
    } else if (name == "nouveau") {
      score += 10;
    } else {
      return -1;
    }

    if (lbl.contains("junction") || lbl.contains("edge")) {
      score += 30;
    } else if (lbl.contains("gpu") || lbl.contains("mem")) {
      score += 25;
    }

    return score;
  }

  bool isInactiveRuntimeStatus(const std::string& status) {
    const std::string normalized = StringUtils::toLower(status);
    return normalized == "suspended" || normalized == "suspending";
  }

  // A runtime-suspended GPU has no reading to give, and a sysfs attribute that goes through the
  // driver resumes it. power/runtime_status is served by the PM core, so asking never wakes it.
  // Devices without runtime PM report "unsupported" and are read normally.
  bool isDeviceRuntimeSuspended(const std::filesystem::path& devicePath) {
    const auto status = FileUtils::readSmallTextFile(devicePath / "power" / "runtime_status");
    return status.has_value() && isInactiveRuntimeStatus(*status);
  }

  bool isGpuHwmonAwake(const std::filesystem::path& hwmonPath) {
    const auto deviceLink = hwmonPath / "device";
    if (!std::filesystem::exists(deviceLink)) {
      return true;
    }
    return !isDeviceRuntimeSuspended(deviceLink);
  }

  bool isDrmCardName(const std::string& name) {
    if (!name.starts_with("card") || name.size() == 4) {
      return false;
    }
    return std::all_of(name.begin() + 4, name.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
  }

  std::filesystem::path findAmdGpuHwmonPath(const std::filesystem::path& devicePath) {
    namespace fs = std::filesystem;

    const fs::path hwmonDir = devicePath / "hwmon";
    std::error_code ec;
    if (!fs::is_directory(hwmonDir, ec)) {
      return {};
    }

    for (const auto& entry : fs::directory_iterator{hwmonDir, ec}) {
      if (entry.is_directory()) {
        return entry.path();
      }
    }
    return {};
  }

  std::vector<AmdGpuSysfsDevice> findAmdGpuSysfsDevices() {
    namespace fs = std::filesystem;

    std::vector<AmdGpuSysfsDevice> devices;
    const fs::path drmRoot{"/sys/class/drm"};
    std::error_code ec;
    if (!fs::is_directory(drmRoot, ec)) {
      return devices;
    }

    for (const auto& entry : fs::directory_iterator{drmRoot, ec}) {
      if (!entry.is_directory() || !isDrmCardName(entry.path().filename().string())) {
        continue;
      }

      const fs::path devicePath = entry.path() / "device";
      if (!fs::exists(devicePath)) {
        continue;
      }

      if (FileUtils::readSmallTextFile(devicePath / "vendor").value_or("") != "0x1002") {
        continue;
      }

      const fs::path driverLink = fs::read_symlink(devicePath / "driver", ec);
      if (ec || driverLink.filename().string() != "amdgpu") {
        continue;
      }

      // Skipping a suspended card leaves multi-GPU systems reading the one that is awake, which is
      // the one doing the rendering.
      if (isDeviceRuntimeSuspended(devicePath)) {
        continue;
      }

      AmdGpuSysfsDevice device;
      device.devicePath = devicePath;
      device.hwmonPath = findAmdGpuHwmonPath(devicePath);
      device.hasBusy = fs::exists(devicePath / "gpu_busy_percent");
      device.hasVram = fs::exists(devicePath / "mem_info_vram_total");
      if (!device.hwmonPath.empty()) {
        device.hasTemp = fs::exists(device.hwmonPath / "temp1_input");
      }

      if (device.hasBusy || device.hasVram || device.hasTemp) {
        devices.push_back(std::move(device));
      }
    }

    return devices;
  }

  std::optional<SysfsGpuUsageReading> readAmdGpuSysfsUsage() {
    for (const auto& device : findAmdGpuSysfsDevices()) {
      if (!device.hasBusy) {
        continue;
      }
      const std::filesystem::path busyPath = device.devicePath / "gpu_busy_percent";
      const auto value = readUint64File(busyPath);
      if (!value.has_value()) {
        continue;
      }

      return SysfsGpuUsageReading{
          .percent = static_cast<double>(std::clamp<std::uint64_t>(*value, 0, 100)),
          .source = std::format("amdgpu sysfs:{}", busyPath.string()),
      };
    }

    return std::nullopt;
  }

  std::optional<TempSensorReading> readAmdGpuSysfsTempSensor() {
    for (const auto& device : findAmdGpuSysfsDevices()) {
      if (!device.hasTemp) {
        continue;
      }

      const std::filesystem::path tempPath = device.hwmonPath / "temp1_input";
      const auto tempC = readTempInputCelsius(tempPath);
      if (!tempC.has_value()) {
        continue;
      }

      return TempSensorReading{
          .tempC = *tempC, .score = 0, .source = std::format("amdgpu sysfs:{}", tempPath.string())
      };
    }

    return std::nullopt;
  }

  std::optional<GpuVramReading> readAmdGpuVram() {
    GpuVramReading total;
    int deviceCount = 0;
    std::string firstSource;

    for (const auto& device : findAmdGpuSysfsDevices()) {
      if (!device.hasVram) {
        continue;
      }

      const std::filesystem::path usedPath = device.devicePath / "mem_info_vram_used";
      const std::filesystem::path totalPath = device.devicePath / "mem_info_vram_total";
      const auto used = readUint64File(usedPath);
      const auto available = readUint64File(totalPath);
      if (!used.has_value() || !available.has_value() || *available == 0 || *used > *available) {
        continue;
      }

      ++deviceCount;
      if (firstSource.empty()) {
        firstSource = usedPath.string();
      }
      mergeGpuVram(
          total, GpuVramReading{.usedBytes = *used, .totalBytes = *available, .source = {}, .isNvidia = false}
      );
    }

    if (deviceCount <= 0 || !hasUsableVram(total)) {
      return std::nullopt;
    }

    total.source = deviceCount == 1 ? std::format("amdgpu:{}", firstSource)
                                    : std::format("amdgpu sysfs ({} devices)", deviceCount);
    return total;
  }

  noctalia::system::cpu_temp::ProbeResult readCpuTempSensor(const SystemConfig::MonitorConfig& config) {
    try {
      return noctalia::system::cpu_temp::read("/sys/class/hwmon", "/sys/class/thermal", config.cpuTempSensorPath);
    } catch (...) {
      return noctalia::system::cpu_temp::ProbeResult{
          .reading = std::nullopt, .error = "CPU temperature sensor scan failed"
      };
    }
  }

  GpuHwmonProbe readGpuHwmonTempSensor() {
    namespace fs = std::filesystem;

    GpuHwmonProbe probe;
    const fs::path hwmonRoot{"/sys/class/hwmon"};
    if (!fs::exists(hwmonRoot) || !fs::is_directory(hwmonRoot)) {
      return probe;
    }

    int bestScore = -1;
    for (const auto& hwmonEntry : fs::directory_iterator{hwmonRoot}) {
      if (!hwmonEntry.is_directory()) {
        continue;
      }

      const std::string hwmonName = FileUtils::readSmallTextFile(hwmonEntry.path() / "name").value_or("");
      const int nameScore = scoreGpuHwmonSensor(hwmonName, "");
      if (nameScore < 0) {
        continue;
      }

      const std::string normalizedName = StringUtils::toLower(hwmonName);
      const bool isNvidia = normalizedName == "nvidia" || normalizedName.contains("nvidia");

      if (!isGpuHwmonAwake(hwmonEntry.path())) {
        continue;
      }

      for (const auto& fileEntry : fs::directory_iterator{hwmonEntry.path()}) {
        if (!fileEntry.is_regular_file()) {
          continue;
        }

        const std::string fileName = fileEntry.path().filename().string();
        if (!fileName.starts_with("temp") || !fileName.ends_with("_input")) {
          continue;
        }

        const std::string base = fileName.substr(0, fileName.size() - 6);
        const std::string label = FileUtils::readSmallTextFile(hwmonEntry.path() / (base + "_label")).value_or("");
        const auto tempC = readTempInputCelsius(fileEntry.path());
        if (!tempC.has_value()) {
          continue;
        }

        const int score = scoreGpuHwmonSensor(hwmonName, label);
        if (isNvidia) {
          probe.foundNvidia = true;
        }
        if (isBetterHwmonSensor(
                score, *tempC, bestScore,
                probe.reading.has_value() ? std::optional<double>{probe.reading->tempC} : std::nullopt
            )) {
          bestScore = score;
          probe.reading = TempSensorReading{
              .tempC = *tempC,
              .score = score,
              .source = formatHwmonTempSource(hwmonName, label, fileEntry.path()),
              .isNvidia = isNvidia
          };
        }
      }
    }

    return probe;
  }

  constexpr Logger kLog("sysmon");

  std::uint64_t readZfsEvictableArcKb() {
    std::ifstream file{"/proc/spl/kstat/zfs/arcstats"};
    if (!file.is_open()) {
      return 0;
    }

    std::uint64_t arcSize = 0;
    std::uint64_t arcMin = 0;
    std::string line;
    while (std::getline(file, line)) {
      std::string key;
      std::uint32_t type = 0;
      std::uint64_t value = 0;

      std::istringstream iss{line};
      if (iss >> key >> type >> value) {
        if (key == "size") {
          arcSize = value;
        } else if (key == "c_min") {
          arcMin = value;
        }
      }
    }

    if (arcSize > arcMin) {
      return (arcSize - arcMin) / 1024;
    }
    return 0;
  }

} // namespace

SystemMonitorService::SystemMonitorService(const SystemConfig::MonitorConfig& config) {
  m_latest = makeInitialHistoryStats();
  m_history.fill(m_latest);
  applyConfig(config);
}

SystemMonitorService::~SystemMonitorService() { stop(); }

bool SystemMonitorService::isRunning() const noexcept { return m_running.load(); }

SystemConfig::MonitorConfig SystemMonitorService::pollConfig() const {
  std::scoped_lock lock{m_configMutex};
  return m_pollConfig;
}

std::chrono::steady_clock::duration SystemMonitorService::historySampleInterval() const noexcept {
  std::scoped_lock lock{m_configMutex};
  return m_historyInterval;
}

void SystemMonitorService::applyConfig(const SystemConfig::MonitorConfig& config) {
  const SystemConfig::MonitorConfig sanitized = sanitizeMonitorConfig(config);
  {
    std::scoped_lock lock{m_configMutex};
    m_pollConfig = sanitized;
    m_historyInterval = pollDuration(effectiveHistoryPollSeconds(sanitized));
  }
  {
    // The generation must be published under the wake mutex, or the increment can land after the
    // sampling thread evaluated its predicate but before it blocks, losing the wakeup.
    std::scoped_lock wakeLock{m_wakeMutex};
    m_wakeGeneration.fetch_add(1, std::memory_order_relaxed);
  }
  m_wakeCv.notify_all();
  setEnabled(sanitized.enabled);
}

void SystemMonitorService::setEnabled(bool enabled) {
  if (enabled) {
    if (!m_running.load()) {
      start();
    }
  } else {
    stop();
  }
}

SystemStats SystemMonitorService::latest() const {
  std::scoped_lock lock{m_statsMutex};
  return m_latest;
}

std::vector<SystemStats> SystemMonitorService::history(int windowSize) const {
  std::scoped_lock lock{m_statsMutex};
  return historyWindowFromRing(m_history, m_historyHead, windowSize);
}

double SystemMonitorService::netRxBytesPerSec(std::string_view interfaceName) const {
  std::scoped_lock lock{m_statsMutex};
  return netRxFromStats(m_latest, interfaceName);
}

double SystemMonitorService::netTxBytesPerSec(std::string_view interfaceName) const {
  std::scoped_lock lock{m_statsMutex};
  return netTxFromStats(m_latest, interfaceName);
}

void SystemMonitorService::retainCpuTemp() { m_cpuTempRefs.fetch_add(1, std::memory_order_relaxed); }

void SystemMonitorService::releaseCpuTemp() { m_cpuTempRefs.fetch_sub(1, std::memory_order_relaxed); }

void SystemMonitorService::retainCpuCores() {
  if (m_cpuCoreRefs.fetch_add(1, std::memory_order_relaxed) != 0) {
    return;
  }
  // First reference: interrupt the sampler, which may be parked on a long deadline (disk is 10s)
  // or, with every metric disabled, indefinitely. Bumping the generation under the wake mutex is
  // what makes the wait's predicate observe this; notifying alone would only be re-evaluated
  // against an unchanged predicate and sleep straight through to the old deadline.
  {
    std::scoped_lock wakeLock{m_wakeMutex};
    m_wakeGeneration.fetch_add(1, std::memory_order_relaxed);
  }
  m_wakeCv.notify_all();
}

void SystemMonitorService::releaseCpuCores() {
  // The samples are deliberately left in place. Recreating a widget releases the old reference
  // before the new one retains, so the count dips to zero for a few ms on every bar reload;
  // clearing here would blank the data and force each consumer to redraw from nothing. The
  // sampler reseeds on the next retain, so nothing is averaged across the pause.
  m_cpuCoreRefs.fetch_sub(1, std::memory_order_relaxed);
}

void SystemMonitorService::releaseGpuRef(std::atomic<int>& refs) {
  {
    std::scoped_lock lock{m_wakeMutex};
    if (refs.fetch_sub(1, std::memory_order_relaxed) != 1) {
      return;
    }
    // Drop vendor-library sessions promptly after the last consumer leaves, even with a
    // long poll interval. Only the sampling thread may destroy the GPU readers.
    m_wakeGeneration.fetch_add(1, std::memory_order_relaxed);
  }
  m_wakeCv.notify_all();
}

void SystemMonitorService::retainGpuTemp() { m_gpuTempRefs.fetch_add(1, std::memory_order_relaxed); }

void SystemMonitorService::releaseGpuTemp() { releaseGpuRef(m_gpuTempRefs); }

void SystemMonitorService::retainGpuUsage() { m_gpuUsageRefs.fetch_add(1, std::memory_order_relaxed); }

void SystemMonitorService::releaseGpuUsage() { releaseGpuRef(m_gpuUsageRefs); }

void SystemMonitorService::retainGpuVram() { m_gpuVramRefs.fetch_add(1, std::memory_order_relaxed); }

void SystemMonitorService::releaseGpuVram() { releaseGpuRef(m_gpuVramRefs); }

namespace {
  struct DiskStatvfsData {
    float percent = 0.0F;
    std::uint64_t totalBytes = 0;
    std::uint64_t freeBytes = 0;
    std::uint64_t availBytes = 0;
    bool valid = false;
  };

  DiskStatvfsData readDiskStatvfs(const std::string& path) {
    struct statvfs sv{};
    if (::statvfs(path.c_str(), &sv) != 0 || sv.f_blocks == 0) {
      return {};
    }
    const auto total = static_cast<double>(sv.f_blocks);
    const auto freeBlks = static_cast<double>(sv.f_bfree);
    const double used = total - freeBlks;
    // Like df: blocks reserved for root count as neither used nor available.
    const double usable = used + static_cast<double>(sv.f_bavail);
    const auto frSize = static_cast<std::uint64_t>(sv.f_frsize);
    return DiskStatvfsData{
        .percent = usable > 0.0 ? static_cast<float>(100.0 * used / usable) : 0.0F,
        .totalBytes = static_cast<std::uint64_t>(sv.f_blocks) * frSize,
        .freeBytes = static_cast<std::uint64_t>(sv.f_bfree) * frSize,
        .availBytes = static_cast<std::uint64_t>(sv.f_bavail) * frSize,
        .valid = true,
    };
  }
} // namespace

void SystemMonitorService::retainDiskPath(const std::string& path) {
  const auto initial = readDiskStatvfs(path);
  std::scoped_lock lock{m_statsMutex};
  auto& disk = m_diskHistories[path];
  if (disk.refs == 0) {
    disk.latestPercent = initial.percent;
    disk.latestTotalBytes = initial.totalBytes;
    disk.latestFreeBytes = initial.freeBytes;
    disk.latestAvailBytes = initial.availBytes;
    disk.history.fill(initial.percent);
  }
  ++disk.refs;
}

void SystemMonitorService::releaseDiskPath(const std::string& path) {
  std::scoped_lock lock{m_statsMutex};
  const auto it = m_diskHistories.find(path);
  if (it == m_diskHistories.end()) {
    return;
  }
  --it->second.refs;
  if (it->second.refs <= 0) {
    m_diskHistories.erase(it);
  }
}

std::optional<DiskStats> SystemMonitorService::diskStats(const std::string& path) const {
  std::scoped_lock lock{m_statsMutex};
  const auto it = m_diskHistories.find(path);
  if (it == m_diskHistories.end() || it->second.latestTotalBytes == 0) {
    return std::nullopt;
  }
  return DiskStats{
      .usagePercent = it->second.latestPercent,
      .totalBytes = it->second.latestTotalBytes,
      .freeBytes = it->second.latestFreeBytes,
      .availableBytes = it->second.latestAvailBytes,
  };
}

float SystemMonitorService::diskUsagePercent(const std::string& path) const {
  std::scoped_lock lock{m_statsMutex};
  const auto it = m_diskHistories.find(path);
  return it != m_diskHistories.end() ? it->second.latestPercent : 0.0F;
}

std::uint64_t SystemMonitorService::diskTotalBytes(const std::string& path) const {
  std::scoped_lock lock{m_statsMutex};
  const auto it = m_diskHistories.find(path);
  return it != m_diskHistories.end() ? it->second.latestTotalBytes : 0;
}

std::uint64_t SystemMonitorService::diskFreeBytes(const std::string& path) const {
  std::scoped_lock lock{m_statsMutex};
  const auto it = m_diskHistories.find(path);
  return it != m_diskHistories.end() ? it->second.latestFreeBytes : 0;
}

std::uint64_t SystemMonitorService::diskAvailBytes(const std::string& path) const {
  std::scoped_lock lock{m_statsMutex};
  const auto it = m_diskHistories.find(path);
  return it != m_diskHistories.end() ? it->second.latestAvailBytes : 0;
}

std::vector<float> SystemMonitorService::diskHistory(const std::string& path, int windowSize) const {
  std::scoped_lock lock{m_statsMutex};
  const auto it = m_diskHistories.find(path);
  if (it == m_diskHistories.end() || windowSize <= 0) {
    return {};
  }
  return historyWindowFromRing(it->second.history, m_historyHead, windowSize);
}

void SystemMonitorService::start() {
  if (m_running.load()) {
    return;
  }

  logDetectedSources();
  m_running = true;
  m_prevNetBytes.clear();
  try {
    m_thread = std::thread([this] { samplingLoop(); });
  } catch (...) {
    m_running = false;
    throw;
  }
}

void SystemMonitorService::stop() {
  {
    std::scoped_lock wakeLock{m_wakeMutex};
    m_running = false;
  }
  m_wakeCv.notify_all();
  if (m_thread.joinable()) {
    m_thread.join();
  }
  releaseGpuReaders();
}

void SystemMonitorService::logDetectedSources() {
  const SystemConfig::MonitorConfig pollCfg = pollConfig();
  const auto cpu = noctalia::system::cpu_stat::readTotals();
  const auto mem = readMemoryKb();
  const auto net = readNetBytes();
  const auto load = readLoadAvg();

  kLog.info(
      "detected stats sources: cpu={} memory={} network={} load={} disk=statvfs",
      cpu.has_value() ? "/proc/stat" : "unavailable", mem.has_value() ? "/proc/meminfo" : "unavailable",
      net.has_value() ? std::format("/proc/net/dev ({} active)", net->size()) : std::string{"unavailable"},
      load.has_value() ? "/proc/loadavg" : "unavailable"
  );

  const auto cpuTemp = readCpuTempSensor(pollCfg);
  if (cpuTemp.reading.has_value()) {
    kLog.info("detected CPU temperature source: {} ({:.0F}C)", cpuTemp.reading->source, cpuTemp.reading->tempC);
  } else if (!cpuTemp.error.empty()) {
    kLog.warn("detected CPU temperature source: unavailable; {}", cpuTemp.error);
  } else {
    kLog.info("detected CPU temperature source: unavailable");
  }

  // GPU sources are reported from the sampling thread on the first probe: detecting them here would
  // wake a discrete GPU at startup even when nothing displays a GPU stat.
  if (pollCfg.gpuPollSeconds <= 0.0F) {
    kLog.info("GPU monitoring disabled");
  }
}

void SystemMonitorService::samplingLoop() {
  using Clock = std::chrono::steady_clock;

  namespace cpu_stat = noctalia::system::cpu_stat;

  auto prevCpu = cpu_stat::readTotals();
  std::optional<std::vector<cpu_stat::Totals>> prevCpuCores;
  bool cpuCoresWasEnabled = false;
  noctalia::system::cpu_freq::Reader cpuFreqReader;
  auto nextCpu = Clock::now();
  auto nextCpuCores = Clock::now();
  auto nextGpu = Clock::now();
  auto nextMemory = Clock::now();
  auto nextNetwork = Clock::now();
  auto nextDisk = Clock::now();
  auto nextHistory = Clock::now();

  while (m_running.load()) {
    const std::uint64_t wakeGeneration = m_wakeGeneration.load();
    const SystemConfig::MonitorConfig pollCfg = pollConfig();
    const float historyPollSeconds = effectiveHistoryPollSeconds(pollCfg);

    // A poll value of 0 disables that metric: it is never sampled and never schedules a wakeup.
    const bool cpuEnabled = pollCfg.cpuPollSeconds > 0.0F;
    const bool gpuEnabled = pollCfg.gpuPollSeconds > 0.0F;
    const bool memoryEnabled = pollCfg.memoryPollSeconds > 0.0F;
    const bool networkEnabled = pollCfg.networkPollSeconds > 0.0F;
    const bool diskEnabled = pollCfg.diskPollSeconds > 0.0F;
    const bool historyEnabled = historyPollSeconds > 0.0F;
    // Per-core is opt-in via retainCpuCores() and runs on a fixed 1s cadence, deliberately
    // independent of cpu_poll_seconds (default 2s): consumers want per-second resolution, and
    // pinning it here leaves aggregate CPU behavior untouched whatever the user configures.
    const bool cpuCoresEnabled = m_cpuCoreRefs.load(std::memory_order_relaxed) > 0;
    // Resuming after a pause: the previous sample predates the gap, so a delta against it would
    // cover the whole pause rather than one second. Drop it and seed afresh.
    if (cpuCoresEnabled && !cpuCoresWasEnabled) {
      prevCpuCores.reset();
    }
    cpuCoresWasEnabled = cpuCoresEnabled;

    const bool pollGpuTemp = m_gpuTempRefs.load(std::memory_order_relaxed) > 0;
    const bool pollGpuUsage = m_gpuUsageRefs.load(std::memory_order_relaxed) > 0;
    const bool pollGpuVram = m_gpuVramRefs.load(std::memory_order_relaxed) > 0;
    const bool gpuRetained = pollGpuTemp || pollGpuUsage || pollGpuVram;

    if (!gpuEnabled) {
      releaseGpuReaders();
      m_gpuSourcesLogged = false;
    } else if (!gpuRetained) {
      // An initialized NVML or ROCm SMI session is a live handle on the GPU, which on hybrid
      // graphics can hold a discrete card awake on its own. Drop the readers once nothing displays
      // a GPU stat; the next consumer re-creates them.
      releaseGpuReaders();
    }

    const auto cpuInterval = pollDuration(pollCfg.cpuPollSeconds);
    const auto gpuInterval = pollDuration(pollCfg.gpuPollSeconds);
    const auto memoryInterval = pollDuration(pollCfg.memoryPollSeconds);
    const auto networkInterval = pollDuration(pollCfg.networkPollSeconds);
    const auto diskInterval = pollDuration(pollCfg.diskPollSeconds);
    const auto historyInterval = pollDuration(historyPollSeconds);

    const auto now = Clock::now();
    bool statsTouched = false;

    if (cpuEnabled && now >= nextCpu) {
      const auto currentCpu = cpu_stat::readTotals();
      if (prevCpu.has_value() && currentCpu.has_value()) {
        if (const auto usage = cpu_stat::usageBetween(*prevCpu, *currentCpu); usage.has_value()) {
          std::scoped_lock lock{m_statsMutex};
          m_latest.cpuUsagePercent = *usage;
        }
      }
      if (currentCpu.has_value()) {
        prevCpu = currentCpu;
      }

      if (const auto la = readLoadAvg(); la.has_value()) {
        std::scoped_lock lock{m_statsMutex};
        m_latest.loadAvg1 = (*la)[0];
        m_latest.loadAvg5 = (*la)[1];
        m_latest.loadAvg15 = (*la)[2];
      }

      if (m_cpuTempRefs.load(std::memory_order_relaxed) > 0) {
        std::optional<double> cpuTemp = readCpuTempCelsius(pollCfg);
        std::scoped_lock lock{m_statsMutex};
        if (cpuTemp.has_value()) {
          m_latest.cpuTempC = cpuTemp;
          m_latest.cpuTempAvailable = true;
        } else if (!m_latest.cpuTempC.has_value()) {
          m_latest.cpuTempC = 40.0;
          m_latest.cpuTempAvailable = false;
        }
      }

      nextCpu = now + cpuInterval;
      const auto freq = cpuFreqReader.read();
      {
        std::scoped_lock lock{m_statsMutex};
        m_latest.cpuFreqAvailable = freq.curMhz.has_value();
        m_latest.cpuFreqMhz = freq.curMhz.value_or(0.0);
        m_latest.cpuMaxFreqMhz = freq.curMhz.has_value() ? freq.maxMhz : std::nullopt;
      }
      statsTouched = true;
    }

    if (cpuCoresEnabled && now >= nextCpuCores) {
      auto currentCores = cpu_stat::readCoreTotals();
      if (currentCores.has_value()) {
        // A core count change (hotplug / offlining) makes the previous sample unusable: reseed
        // and emit nothing this tick rather than indexing across mismatched vectors.
        if (prevCpuCores.has_value() && prevCpuCores->size() == currentCores->size()) {
          std::vector<double> usage;
          usage.reserve(currentCores->size());
          for (std::size_t i = 0; i < currentCores->size(); ++i) {
            const auto core = cpu_stat::usageBetween((*prevCpuCores)[i], (*currentCores)[i]);
            if (!core.has_value()) {
              // A stalled or reset counter makes the whole vector suspect, so keep the previous
              // values for this tick rather than publishing a core as 0%, which reads as idle.
              usage.clear();
              break;
            }
            usage.push_back(*core);
          }
          if (!usage.empty()) {
            std::scoped_lock lock{m_statsMutex};
            m_latest.cpuCoreUsagePercent = std::move(usage);
          }
        }
        prevCpuCores = std::move(currentCores);
      }
      nextCpuCores = now + kCpuCoreInterval;
      // Deliberately does not set statsTouched. sampledAt drives the sysmon widgets' graph
      // scheduling and scroll animation, which are scaled to the history interval; bumping it on
      // this off-cadence tick would restart their scroll mid-sweep once a second.
    }

    if (memoryEnabled && now >= nextMemory) {
      if (const auto memKb = readMemoryKb(); memKb.has_value()) {
        std::scoped_lock lock{m_statsMutex};
        m_latest.ramTotalMb = memKb->totalKb / 1024;
        m_latest.ramUsedMb = memKb->usedKb / 1024;
        if (memKb->totalKb > 0) {
          m_latest.ramUsagePercent = 100.0 * static_cast<double>(memKb->usedKb) / static_cast<double>(memKb->totalKb);
        }
      }
      nextMemory = now + memoryInterval;
      statsTouched = true;
    }

    if (networkEnabled && now >= nextNetwork) {
      if (const auto currentNetBytes = readNetBytes(); currentNetBytes.has_value()) {
        const double intervalSeconds = std::chrono::duration<double>(networkInterval).count();
        const double scale = intervalSeconds > 0.0 ? 1.0 / intervalSeconds : 1.0;
        double totalRx = 0.0;
        double totalTx = 0.0;
        double virtualRx = 0.0;
        double virtualTx = 0.0;
        bool hasPhysical = false;
        std::unordered_map<std::string, SystemStats::NetThroughput> byInterface;
        for (const auto& [iface, cur] : *currentNetBytes) {
          const auto it = m_prevNetBytes.find(iface);
          double ifaceRx = 0.0;
          double ifaceTx = 0.0;
          if (it != m_prevNetBytes.end()) {
            if (cur.rx >= it->second.rx) {
              ifaceRx = static_cast<double>(cur.rx - it->second.rx) * scale;
            }
            if (cur.tx >= it->second.tx) {
              ifaceTx = static_cast<double>(cur.tx - it->second.tx) * scale;
            }
          }
          if (isPhysicalInterface(iface)) {
            hasPhysical = true;
            totalRx += ifaceRx;
            totalTx += ifaceTx;
          } else if (iface != "lo") {
            virtualRx += ifaceRx;
            virtualTx += ifaceTx;
          }
          byInterface.emplace(iface, SystemStats::NetThroughput{.rxBytesPerSec = ifaceRx, .txBytesPerSec = ifaceTx});
        }
        if (!hasPhysical) {
          totalRx = virtualRx;
          totalTx = virtualTx;
        }
        m_prevNetBytes = *currentNetBytes;
        std::scoped_lock lock{m_statsMutex};
        m_latest.netRxBytesPerSec = totalRx;
        m_latest.netTxBytesPerSec = totalTx;
        m_latest.netThroughputByInterface = std::move(byInterface);
      }
      nextNetwork = now + networkInterval;
      statsTouched = true;
    }

    if (gpuEnabled && now >= nextGpu) {
      if (gpuRetained) {
        const NvidiaDisplayDeviceState nvidiaDisplayState = detectNvidiaPciDisplayDeviceState();
        // The first probe doubles as source detection: it reports what each retained stat resolved to.
        const bool logSources = !m_gpuSourcesLogged;
        m_gpuSourcesLogged = true;

        if (pollGpuTemp) {
          const auto gpuTemp = readGpuTempData(nvidiaDisplayState);
          if (logSources) {
            if (gpuTemp.tempC.has_value()) {
              kLog.info(
                  "detected GPU temperature source: {} ({:.0F}C); {}", gpuTemp.source, *gpuTemp.tempC, gpuTemp.detail
              );
            } else {
              kLog.info("detected GPU temperature source: unavailable; {}", gpuTemp.detail);
            }
          }
          std::scoped_lock lock{m_statsMutex};
          if (gpuTemp.tempC.has_value()) {
            m_latest.gpuTempC = gpuTemp.tempC;
          }
        }
        if (pollGpuUsage) {
          const auto gpuUsage = readGpuUsageData(nvidiaDisplayState);
          if (logSources) {
            if (gpuUsage.percent.has_value()) {
              kLog.info("detected GPU usage source: {} ({:.0F}%)", gpuUsage.source, *gpuUsage.percent);
            } else if (!gpuUsage.source.empty()) {
              // Counter-delta sources have nothing to report until their second sample.
              kLog.info("detected GPU usage source: {} (awaiting first sample)", gpuUsage.source);
            } else {
              kLog.info("detected GPU usage source: unavailable");
            }
          }
          std::scoped_lock lock{m_statsMutex};
          if (gpuUsage.percent.has_value()) {
            m_latest.gpuUsagePercent = gpuUsage.percent;
          }
        }
        if (pollGpuVram) {
          const auto gpuVram = readGpuVramData(nvidiaDisplayState);
          if (logSources) {
            if (gpuVram.has_value()) {
              kLog.info(
                  "detected GPU VRAM source: {} ({} / {})", gpuVram->source,
                  FormatUnits::formatBinaryBytesAsGib(gpuVram->usedBytes),
                  FormatUnits::formatBinaryBytesAsGib(gpuVram->totalBytes)
              );
            } else {
              kLog.info("detected GPU VRAM source: unavailable");
            }
          }
          if (gpuVram.has_value()) {
            std::scoped_lock lock{m_statsMutex};
            m_latest.gpuVramUsedBytes = gpuVram->usedBytes;
            m_latest.gpuVramTotalBytes = gpuVram->totalBytes;
          }
        }
      }
      nextGpu = now + gpuInterval;
      statsTouched = true;
    }

    if (diskEnabled && now >= nextDisk) {
      if (const auto memKb = readMemoryKb(); memKb.has_value()) {
        std::scoped_lock lock{m_statsMutex};
        m_latest.swapTotalMb = memKb->swapTotalKb / 1024;
        m_latest.swapUsedMb = memKb->swapUsedKb / 1024;
      }
      std::vector<std::string> diskPaths;
      {
        std::scoped_lock lock{m_statsMutex};
        diskPaths.reserve(m_diskHistories.size());
        for (const auto& [path, disk] : m_diskHistories) {
          if (disk.refs > 0) {
            diskPaths.push_back(path);
          }
        }
      }
      for (const auto& path : diskPaths) {
        const auto data = readDiskStatvfs(path);
        std::scoped_lock lock{m_statsMutex};
        const auto it = m_diskHistories.find(path);
        if (it != m_diskHistories.end() && it->second.refs > 0) {
          it->second.latestPercent = data.percent;
          it->second.latestTotalBytes = data.totalBytes;
          it->second.latestFreeBytes = data.freeBytes;
          it->second.latestAvailBytes = data.availBytes;
        }
      }
      nextDisk = now + diskInterval;
    }

    if (statsTouched) {
      std::scoped_lock lock{m_statsMutex};
      m_latest.sampledAt = now;
      m_latest.sampledAtWall = std::chrono::system_clock::now();
    }

    if (historyEnabled && now >= nextHistory) {
      std::scoped_lock lock{m_statsMutex};
      const auto writeIndex = static_cast<std::size_t>(m_historyHead);
      m_history[writeIndex] = m_latest;
      // Per-core usage is live-only: the graphs plot the aggregate, and history() consumers would
      // otherwise see a series populated only while someone holds a per-core reference. clear()
      // keeps the slot's capacity, so the ring does not churn allocations.
      m_history[writeIndex].cpuCoreUsagePercent.clear();
      for (auto& [path, disk] : m_diskHistories) {
        if (disk.refs <= 0) {
          continue;
        }
        (void)path;
        disk.history[writeIndex] = disk.latestPercent;
      }
      m_historyHead = (m_historyHead + 1) % kHistorySize;
      nextHistory = now + historyInterval;
    }

    // Only enabled metrics schedule a wakeup; if all are disabled we sleep until stopped or
    // until a config change re-enables one (applyConfig notifies the wake cv).
    auto nextWake = Clock::time_point::max();
    const auto considerWake = [&](bool enabled, Clock::time_point at) {
      if (enabled) {
        nextWake = std::min(nextWake, at);
      }
    };
    considerWake(cpuEnabled, nextCpu);
    considerWake(cpuCoresEnabled, nextCpuCores);
    considerWake(gpuEnabled, nextGpu);
    considerWake(memoryEnabled, nextMemory);
    considerWake(networkEnabled, nextNetwork);
    considerWake(diskEnabled, nextDisk);
    considerWake(historyEnabled, nextHistory);

    std::unique_lock wakeLock{m_wakeMutex};
    m_wakeCv.wait_until(wakeLock, nextWake, [this, wakeGeneration] {
      return !m_running.load() || m_wakeGeneration.load() != wakeGeneration;
    });
  }
}

void SystemMonitorService::releaseGpuReaders() {
  m_nvidiaNvmlReader.reset();
  m_amdRsmiReader.reset();
  m_intelGpuReader.reset();
}

std::optional<SystemMonitorService::MemData> SystemMonitorService::readMemoryKb() {
  std::ifstream file{"/proc/meminfo"};
  if (!file.is_open()) {
    return std::nullopt;
  }

  std::string key;
  std::uint64_t value_kb = 0;
  std::string unit;

  std::uint64_t totalKb = 0;
  std::uint64_t availableKb = 0;
  std::uint64_t swapTotalKb = 0;
  std::uint64_t swapFreeKb = 0;

  while (file >> key >> value_kb >> unit) {
    if (key == "MemTotal:") {
      totalKb = value_kb;
    } else if (key == "MemAvailable:") {
      availableKb = value_kb;
    } else if (key == "SwapTotal:") {
      swapTotalKb = value_kb;
    } else if (key == "SwapFree:") {
      swapFreeKb = value_kb;
    }

    // SwapFree appears last, after that there's nothing we need
    if (key == "SwapFree:") {
      break;
    }
  }

  if (totalKb == 0 || availableKb == 0 || availableKb > totalKb) {
    return std::nullopt;
  }

  std::uint64_t zfsArcKb = readZfsEvictableArcKb();
  availableKb = std::min(availableKb + zfsArcKb, totalKb);

  MemData data;
  data.totalKb = totalKb;
  data.usedKb = totalKb - availableKb;
  data.swapTotalKb = swapTotalKb;
  data.swapUsedKb = swapTotalKb > swapFreeKb ? swapTotalKb - swapFreeKb : 0;
  return data;
}

std::optional<double> SystemMonitorService::readCpuTempCelsius(const SystemConfig::MonitorConfig& config) {
  const auto reading = readCpuTempSensor(config);
  return reading.reading.has_value() ? std::optional<double>{reading.reading->tempC} : std::nullopt;
}

SystemMonitorService::NvidiaDisplayDeviceState SystemMonitorService::detectNvidiaPciDisplayDeviceState() {
  namespace fs = std::filesystem;

  const fs::path pciRoot{"/sys/bus/pci/devices"};
  if (!fs::exists(pciRoot) || !fs::is_directory(pciRoot)) {
    return NvidiaDisplayDeviceState::None;
  }

  bool foundInactiveNvidiaDisplay = false;
  for (const auto& entry : fs::directory_iterator{pciRoot}) {
    if (!entry.is_directory()) {
      continue;
    }

    const std::string vendor = StringUtils::toLower(FileUtils::readSmallTextFile(entry.path() / "vendor").value_or(""));
    if (vendor != "0x10de") {
      continue;
    }

    const std::string deviceClass =
        StringUtils::toLower(FileUtils::readSmallTextFile(entry.path() / "class").value_or(""));
    if (!deviceClass.starts_with("0x03")) {
      continue;
    }

    const auto runtimeStatus = FileUtils::readSmallTextFile(entry.path() / "power" / "runtime_status");
    if (runtimeStatus.has_value() && isInactiveRuntimeStatus(*runtimeStatus)) {
      foundInactiveNvidiaDisplay = true;
      continue;
    }
    return NvidiaDisplayDeviceState::Active;
  }

  return foundInactiveNvidiaDisplay ? NvidiaDisplayDeviceState::InactiveOnly : NvidiaDisplayDeviceState::None;
}

sysmon::NvidiaNvmlReader& SystemMonitorService::ensureNvmlReader() {
  if (m_nvidiaNvmlReader == nullptr) {
    m_nvidiaNvmlReader = std::make_unique<sysmon::NvidiaNvmlReader>();
  }
  return *m_nvidiaNvmlReader;
}

sysmon::AmdRsmiReader& SystemMonitorService::ensureAmdRsmiReader() {
  if (m_amdRsmiReader == nullptr) {
    m_amdRsmiReader = std::make_unique<sysmon::AmdRsmiReader>();
  }
  return *m_amdRsmiReader;
}

sysmon::IntelGpuReader& SystemMonitorService::ensureIntelGpuReader() {
  if (m_intelGpuReader == nullptr) {
    m_intelGpuReader = std::make_unique<sysmon::IntelGpuReader>();
  }
  return *m_intelGpuReader;
}

SystemMonitorService::GpuTempData SystemMonitorService::readGpuTempData(NvidiaDisplayDeviceState nvidiaDisplayState) {
  switch (nvidiaDisplayState) {
  case NvidiaDisplayDeviceState::Active: {
    const auto nvml = ensureNvmlReader().readGpuTempSensor();
    return GpuTempData{
        .tempC = nvml.has_value() ? std::optional<double>{nvml->tempC} : std::nullopt,
        .source = nvml.has_value() ? nvml->source : std::string{},
        .detail = nvml.has_value() ? "NVML-only mode active" : "NVML-only mode active; NVML unavailable"
    };
  }
  case NvidiaDisplayDeviceState::InactiveOnly: {
    sysmon::AmdRsmiReader& amdRsmiReader = ensureAmdRsmiReader();
    if (const auto amdRsmi = amdRsmiReader.readTempSensor(); amdRsmi.has_value()) {
      return GpuTempData{
          .tempC = amdRsmi->tempC, .source = amdRsmi->source, .detail = "NVML skipped; using ROCm SMI edge temperature"
      };
    }
    if (amdRsmiReader.ready()) {
      return GpuTempData{
          .tempC = std::nullopt, .source = {}, .detail = "NVML skipped; ROCm SMI temperature unavailable"
      };
    }
    if (const auto amdSysfs = readAmdGpuSysfsTempSensor(); amdSysfs.has_value()) {
      return GpuTempData{
          .tempC = amdSysfs->tempC, .source = amdSysfs->source, .detail = "NVML skipped; using amdgpu sysfs temp1_input"
      };
    }
    const GpuHwmonProbe hwmon = readGpuHwmonTempSensor();
    return GpuTempData{
        .tempC = hwmon.reading.has_value() ? std::optional<double>{hwmon.reading->tempC} : std::nullopt,
        .source = hwmon.reading.has_value() ? hwmon.reading->source : std::string{},
        .detail = "NVML skipped; NVIDIA display device is runtime-suspended"
    };
  }
  case NvidiaDisplayDeviceState::None:
    break;
  }

  sysmon::AmdRsmiReader& amdRsmiReader = ensureAmdRsmiReader();
  if (const auto amdRsmi = amdRsmiReader.readTempSensor(); amdRsmi.has_value()) {
    return GpuTempData{.tempC = amdRsmi->tempC, .source = amdRsmi->source, .detail = "using ROCm SMI edge temperature"};
  }
  if (amdRsmiReader.ready()) {
    return GpuTempData{.tempC = std::nullopt, .source = {}, .detail = "ROCm SMI temperature unavailable"};
  }

  if (const auto amdSysfs = readAmdGpuSysfsTempSensor(); amdSysfs.has_value()) {
    return GpuTempData{
        .tempC = amdSysfs->tempC, .source = amdSysfs->source, .detail = "using amdgpu sysfs temp1_input"
    };
  }

  const GpuHwmonProbe hwmon = readGpuHwmonTempSensor();
  if (hwmon.foundNvidia) {
    return GpuTempData{
        .tempC = hwmon.reading.has_value() ? std::optional<double>{hwmon.reading->tempC} : std::nullopt,
        .source = hwmon.reading.has_value() ? hwmon.reading->source : std::string{},
        .detail = "NVIDIA hwmon present; NVML fallback not needed"
    };
  }

  std::optional<TempSensorReading> best = hwmon.reading;
  if (!hwmon.foundNvidia) {
    const auto nvml = ensureNvmlReader().readGpuTempSensor();
    if (nvml.has_value() && (!best.has_value() || nvml->tempC > best->tempC)) {
      best = nvml;
    }
    return GpuTempData{
        .tempC = best.has_value() ? std::optional<double>{best->tempC} : std::nullopt,
        .source = best.has_value() ? best->source : std::string{},
        .detail = nvml.has_value() ? "NVML fallback available" : "NVML fallback unavailable"
    };
  }

  return GpuTempData{};
}

SystemMonitorService::GpuUsageData SystemMonitorService::readGpuUsageData(NvidiaDisplayDeviceState nvidiaDisplayState) {
  switch (nvidiaDisplayState) {
  case NvidiaDisplayDeviceState::Active:
    if (const auto gpuUsage = ensureNvmlReader().readGpuUsagePercent(); gpuUsage.has_value()) {
      return GpuUsageData{.percent = gpuUsage, .source = "nvml"};
    }
    return GpuUsageData{};
  case NvidiaDisplayDeviceState::InactiveOnly: {
    sysmon::AmdRsmiReader& amdRsmiReader = ensureAmdRsmiReader();
    if (const auto rsmi = amdRsmiReader.readUsage(); rsmi.has_value()) {
      return GpuUsageData{.percent = rsmi->percent, .source = rsmi->source};
    }
    if (amdRsmiReader.ready()) {
      return GpuUsageData{};
    }
    if (const auto sysfs = readAmdGpuSysfsUsage(); sysfs.has_value()) {
      return GpuUsageData{.percent = sysfs->percent, .source = sysfs->source};
    }
    // An Optimus laptop with the discrete GPU asleep renders on the Intel integrated GPU.
    return readIntelGpuUsageData();
  }
  case NvidiaDisplayDeviceState::None:
    break;
  }

  {
    sysmon::AmdRsmiReader& amdRsmiReader = ensureAmdRsmiReader();
    if (const auto rsmi = amdRsmiReader.readUsage(); rsmi.has_value()) {
      return GpuUsageData{.percent = rsmi->percent, .source = rsmi->source};
    }
    if (amdRsmiReader.ready()) {
      return GpuUsageData{};
    }
  }

  if (const auto sysfs = readAmdGpuSysfsUsage(); sysfs.has_value()) {
    return GpuUsageData{.percent = sysfs->percent, .source = sysfs->source};
  }

  if (const auto gpuUsage = ensureNvmlReader().readGpuUsagePercent(); gpuUsage.has_value()) {
    return GpuUsageData{.percent = gpuUsage, .source = "nvml"};
  }

  return readIntelGpuUsageData();
}

SystemMonitorService::GpuUsageData SystemMonitorService::readIntelGpuUsageData() {
  sysmon::IntelGpuReader& reader = ensureIntelGpuReader();
  if (!reader.ready()) {
    return GpuUsageData{};
  }
  if (const auto usage = reader.readUsage(); usage.has_value()) {
    return GpuUsageData{.percent = usage->percent, .source = usage->source};
  }
  return GpuUsageData{.percent = std::nullopt, .source = reader.usageSource()};
}

std::optional<SystemMonitorService::GpuVramData> SystemMonitorService::readIntelGpuVram() {
  sysmon::IntelGpuReader& reader = ensureIntelGpuReader();
  if (!reader.ready()) {
    return std::nullopt;
  }
  const auto vram = reader.readVram();
  if (!vram.has_value()) {
    return std::nullopt;
  }
  return GpuVramData{.usedBytes = vram->usedBytes, .totalBytes = vram->totalBytes, .source = vram->source};
}

std::optional<SystemMonitorService::GpuVramData>
SystemMonitorService::readGpuVramData(NvidiaDisplayDeviceState nvidiaDisplayState) {
  switch (nvidiaDisplayState) {
  case NvidiaDisplayDeviceState::Active: {
    const auto nvml = ensureNvmlReader().readGpuVram();
    if (!nvml.has_value() || !hasUsableVram(*nvml)) {
      return std::nullopt;
    }
    return GpuVramData{.usedBytes = nvml->usedBytes, .totalBytes = nvml->totalBytes, .source = nvml->source};
  }
  case NvidiaDisplayDeviceState::InactiveOnly: {
    std::optional<GpuVramReading> combined = readAmdGpuVram();
    if (!combined.has_value()) {
      if (const auto intel = readIntelGpuVram(); intel.has_value()) {
        combined = GpuVramReading{
            .usedBytes = intel->usedBytes, .totalBytes = intel->totalBytes, .source = intel->source, .isNvidia = false
        };
      }
    }
    if (!combined.has_value() || !hasUsableVram(*combined)) {
      return std::nullopt;
    }
    return GpuVramData{
        .usedBytes = combined->usedBytes, .totalBytes = combined->totalBytes, .source = combined->source
    };
  }
  case NvidiaDisplayDeviceState::None:
    break;
  }

  std::optional<GpuVramReading> combined = readAmdGpuVram();

  const auto nvml = ensureNvmlReader().readGpuVram();
  if (nvml.has_value()) {
    if (combined.has_value()) {
      mergeGpuVram(*combined, *nvml);
    } else {
      combined = nvml;
    }
  }

  if (const auto intel = readIntelGpuVram(); intel.has_value()) {
    const GpuVramReading reading{
        .usedBytes = intel->usedBytes, .totalBytes = intel->totalBytes, .source = intel->source, .isNvidia = false
    };
    if (combined.has_value()) {
      mergeGpuVram(*combined, reading);
    } else {
      combined = reading;
    }
  }

  if (!combined.has_value() || !hasUsableVram(*combined)) {
    return std::nullopt;
  }
  return GpuVramData{.usedBytes = combined->usedBytes, .totalBytes = combined->totalBytes, .source = combined->source};
}

std::optional<std::unordered_map<std::string, SystemMonitorService::NetIfaceBytes>>
SystemMonitorService::readNetBytes() {
  std::ifstream file{"/proc/net/dev"};
  if (!file.is_open()) {
    return std::nullopt;
  }

  std::unordered_map<std::string, NetIfaceBytes> result;
  std::string line;
  // Skip 2 header lines
  std::getline(file, line);
  std::getline(file, line);

  while (std::getline(file, line)) {
    const auto colonPos = line.find(':');
    if (colonPos == std::string::npos) {
      continue;
    }

    std::string iface = line.substr(0, colonPos);
    while (!iface.empty() && iface.front() == ' ') {
      iface.erase(iface.begin());
    }

    std::istringstream iss{line.substr(colonPos + 1)};
    std::uint64_t rxBytes = 0;
    std::uint64_t val = 0;
    iss >> rxBytes;
    // Skip 7 fields (rx_packets, errs, drop, fifo, frame, compressed, multicast)
    for (int i = 0; i < 7 && iss; ++i) {
      iss >> val;
    }
    std::uint64_t txBytes = 0;
    iss >> txBytes;

    if (rxBytes == 0 && txBytes == 0) {
      continue;
    }

    result[iface] = {rxBytes, txBytes};
  }

  return result;
}

std::optional<std::array<double, 3>> SystemMonitorService::readLoadAvg() {
  std::ifstream file{"/proc/loadavg"};
  if (!file.is_open()) {
    return std::nullopt;
  }

  std::array<double, 3> la{};
  file >> la[0] >> la[1] >> la[2];
  if (file.fail()) {
    return std::nullopt;
  }
  return la;
}
