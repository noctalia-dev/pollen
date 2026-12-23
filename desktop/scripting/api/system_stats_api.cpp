#include "scripting/api/system_stats_api.h"

#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"
#include "system/disk_mounts.h"
#include "system/system_monitor_service.h"
#include "util/file_utils.h"

#include <chrono>
#include <filesystem>
#include <vector>

namespace scripting {

  namespace {
    // systemStats() -> a snapshot of the host's system monitor, or nil when it is unavailable.
    //
    //   { sampledAtMs?, cpu = { usagePercent = 23.4, tempC = 47.0?, freqMhz = 2400.0?, maxFreqMhz = 4800.0? },
    //     ram = { usagePercent, usedMb, totalMb }, swap = { usedMb, totalMb },
    //     gpu = { tempC?, usagePercent?, vramUsedBytes?, vramTotalBytes? },
    //     net = { rxBytesPerSec, txBytesPerSec,
    //             interfaces = { [name] = { rxBytesPerSec, txBytesPerSec } } },
    //     loadAvg = { 1.2, 0.9, 0.7 } }
    //
    // Percentages are 0-100. Absent sensors are nil rather than 0. The first call opts the host
    // into CPU temperature sampling only. GPU sampling requires setGpuMonitoring(true): reading
    // CPU, RAM or network stats must not keep a discrete GPU's monitoring session alive.
    int luau_systemStats(lua_State* L) {
      auto& api = boundOwner<SystemStatsApi>(L);
      auto* monitor = api.runningMonitor();
      if (monitor == nullptr) {
        lua_pushnil(L);
        return 1;
      }

      api.retainCpuTemp();
      const SystemStats stats = monitor->latest();

      lua_createtable(L, 0, 7);
      if (stats.sampledAtWall != std::chrono::system_clock::time_point{}) {
        const double sampledAtMs =
            std::chrono::duration<double, std::milli>(stats.sampledAtWall.time_since_epoch()).count();
        setTableNumber(L, "sampledAtMs", sampledAtMs);
      }

      lua_createtable(L, 0, 4);
      setTableNumber(L, "usagePercent", stats.cpuUsagePercent);
      // cpuTempAvailable false means the service is serving its 40C placeholder, not a reading.
      if (stats.cpuTempAvailable) {
        setTableOptionalNumber(L, "tempC", stats.cpuTempC);
      }
      if (stats.cpuFreqAvailable) {
        setTableNumber(L, "freqMhz", stats.cpuFreqMhz);
        setTableOptionalNumber(L, "maxFreqMhz", stats.cpuMaxFreqMhz);
      }
      lua_setfield(L, -2, "cpu");

      lua_createtable(L, 0, 3);
      setTableNumber(L, "usagePercent", stats.ramUsagePercent);
      setTableNumber(L, "usedMb", static_cast<double>(stats.ramUsedMb));
      setTableNumber(L, "totalMb", static_cast<double>(stats.ramTotalMb));
      lua_setfield(L, -2, "ram");

      lua_createtable(L, 0, 2);
      setTableNumber(L, "usedMb", static_cast<double>(stats.swapUsedMb));
      setTableNumber(L, "totalMb", static_cast<double>(stats.swapTotalMb));
      lua_setfield(L, -2, "swap");

      lua_createtable(L, 0, 4);
      setTableOptionalNumber(L, "tempC", stats.gpuTempC);
      setTableOptionalNumber(L, "usagePercent", stats.gpuUsagePercent);
      setTableOptionalNumber(L, "vramUsedBytes", stats.gpuVramUsedBytes);
      setTableOptionalNumber(L, "vramTotalBytes", stats.gpuVramTotalBytes);
      lua_setfield(L, -2, "gpu");

      lua_createtable(L, 0, 3);
      setTableNumber(L, "rxBytesPerSec", stats.netRxBytesPerSec);
      setTableNumber(L, "txBytesPerSec", stats.netTxBytesPerSec);
      lua_createtable(L, 0, static_cast<int>(stats.netThroughputByInterface.size()));
      for (const auto& [interfaceName, throughput] : stats.netThroughputByInterface) {
        lua_createtable(L, 0, 2);
        setTableNumber(L, "rxBytesPerSec", throughput.rxBytesPerSec);
        setTableNumber(L, "txBytesPerSec", throughput.txBytesPerSec);
        lua_setfield(L, -2, interfaceName.c_str());
      }
      lua_setfield(L, -2, "interfaces");
      lua_setfield(L, -2, "net");

      lua_createtable(L, 3, 0);
      lua_pushnumber(L, stats.loadAvg1);
      lua_rawseti(L, -2, 1);
      lua_pushnumber(L, stats.loadAvg5);
      lua_rawseti(L, -2, 2);
      lua_pushnumber(L, stats.loadAvg15);
      lua_rawseti(L, -2, 3);
      lua_setfield(L, -2, "loadAvg");

      return 1;
    }

    int luau_setGpuMonitoring(lua_State* L) {
      luaL_checktype(L, 1, LUA_TBOOLEAN);
      lua_pushboolean(L, boundOwner<SystemStatsApi>(L).setGpuMonitoring(lua_toboolean(L, 1) != 0) ? 1 : 0);
      return 1;
    }

    // cpuCores() -> array of per-core CPU usage percentages, or nil when the monitor is unavailable
    // or has not produced a sample yet.
    //
    // The first call opts this host into per-core sampling, which costs one extra /proc/stat read per
    // second for as long as the plugin is loaded; systemStats() on its own does not. The first sample
    // needs two reads to diff, so expect nil for up to a second after the first call.
    //
    // Cores are in /proc/stat order. Offline cores are absent from that file, so the length can
    // change across calls and an entry's position is not its core id.
    int luau_cpuCores(lua_State* L) {
      auto& api = boundOwner<SystemStatsApi>(L);
      auto* monitor = api.runningMonitor();
      if (monitor == nullptr) {
        lua_pushnil(L);
        return 1;
      }

      api.retainCpuCores();
      const std::vector<double> cores = monitor->latest().cpuCoreUsagePercent;
      if (cores.empty()) {
        lua_pushnil(L);
        return 1;
      }

      lua_createtable(L, static_cast<int>(cores.size()), 0);
      int coreIndex = 1;
      for (const double core : cores) {
        lua_pushnumber(L, core);
        lua_rawseti(L, -2, coreIndex++);
      }
      return 1;
    }

    // diskMounts() -> physical block-device-backed filesystems, deduped by source and sorted by
    // mount path. Pseudo filesystems, loop/squashfs mounts, and boot mounts are excluded.
    int luau_diskMounts(lua_State* L) {
      const auto mounts = physicalDiskMounts();
      lua_createtable(L, static_cast<int>(mounts.size()), 0);
      int mountIndex = 1;
      for (const auto& mount : mounts) {
        lua_createtable(L, 0, 3);
        setTableString(L, "path", mount.path);
        setTableString(L, "source", mount.source);
        setTableString(L, "filesystem", mount.filesystem);
        lua_rawseti(L, -2, mountIndex++);
      }
      return 1;
    }

    // diskStats(path) -> the latest statvfs snapshot for an absolute path, or nil when the monitor
    // is unavailable or the path cannot be sampled. Each distinct valid path is retained until the
    // plugin is unloaded; ~ is expanded before the path is normalized.
    int luau_diskStats(lua_State* L) {
      const std::string_view rawPath = checkString(L, 1);
      std::filesystem::path path = FileUtils::expandUserPath(std::string(rawPath));
      if (path.empty() || !path.is_absolute()) {
        luaL_argerror(L, 1, "expected an absolute path or ~/...");
      }
      const std::string normalizedPath = path.lexically_normal().string();

      auto& api = boundOwner<SystemStatsApi>(L);
      auto* monitor = api.runningMonitor();
      if (monitor == nullptr || !api.retainDiskPath(normalizedPath)) {
        lua_pushnil(L);
        return 1;
      }

      const auto stats = monitor->diskStats(normalizedPath);
      if (!stats.has_value()) {
        lua_pushnil(L);
        return 1;
      }

      lua_createtable(L, 0, 4);
      setTableNumber(L, "usagePercent", stats->usagePercent);
      setTableNumber(L, "totalBytes", static_cast<double>(stats->totalBytes));
      setTableNumber(L, "freeBytes", static_cast<double>(stats->freeBytes));
      setTableNumber(L, "availableBytes", static_cast<double>(stats->availableBytes));
      return 1;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"systemStats", luau_systemStats}, {"setGpuMonitoring", luau_setGpuMonitoring},
        {"cpuCores", luau_cpuCores},       {"diskMounts", luau_diskMounts},
        {"diskStats", luau_diskStats},
    };
  } // namespace

  SystemStatsApi::~SystemStatsApi() {
    // Null once Application has torn the service down, which it does before the plugin hosts that
    // outlive it are destroyed.
    auto* monitor = m_context.shell.systemMonitor();
    if (monitor == nullptr) {
      return;
    }
    if (m_cpuTempRetained) {
      monitor->releaseCpuTemp();
    }
    setGpuMonitoring(false);
    for (const auto& path : m_diskPaths) {
      monitor->releaseDiskPath(path);
    }
    if (m_cpuCoresRetained) {
      monitor->releaseCpuCores();
    }
  }

  void SystemStatsApi::bindTo(lua_State* L) { bind(L, kFunctions, *this); }

  SystemMonitorService* SystemStatsApi::runningMonitor() const {
    auto* monitor = m_context.shell.systemMonitor();
    return monitor != nullptr && monitor->isRunning() ? monitor : nullptr;
  }

  void SystemStatsApi::retainCpuTemp() {
    if (m_cpuTempRetained) {
      return;
    }
    auto* monitor = m_context.shell.systemMonitor();
    if (monitor == nullptr) {
      return;
    }
    monitor->retainCpuTemp();
    m_cpuTempRetained = true;
  }

  bool SystemStatsApi::setGpuMonitoring(bool enabled) {
    if (enabled == m_gpuRetained) {
      return true;
    }
    auto* monitor = m_context.shell.systemMonitor();
    if (monitor == nullptr) {
      return false;
    }
    if (enabled) {
      monitor->retainGpuTemp();
      monitor->retainGpuUsage();
      monitor->retainGpuVram();
    } else {
      monitor->releaseGpuTemp();
      monitor->releaseGpuUsage();
      monitor->releaseGpuVram();
    }
    m_gpuRetained = enabled;
    return true;
  }

  void SystemStatsApi::retainCpuCores() {
    if (m_cpuCoresRetained) {
      return;
    }
    auto* monitor = m_context.shell.systemMonitor();
    if (monitor == nullptr) {
      return;
    }
    monitor->retainCpuCores();
    m_cpuCoresRetained = true;
  }

  bool SystemStatsApi::retainDiskPath(const std::string& path) {
    if (m_diskPaths.contains(path)) {
      return true;
    }
    auto* monitor = m_context.shell.systemMonitor();
    if (monitor == nullptr) {
      return false;
    }
    monitor->retainDiskPath(path);
    if (!monitor->diskStats(path).has_value()) {
      monitor->releaseDiskPath(path);
      return false;
    }
    m_diskPaths.insert(path);
    return true;
  }

} // namespace scripting
