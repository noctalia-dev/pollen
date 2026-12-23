#pragma once

#include <string>
#include <unordered_set>

struct lua_State;
class SystemMonitorService;

namespace scripting {

  struct ApiModuleContext;

  // CPU, memory, network, GPU and disk readings. The probes a plugin asked for are refcounted in the monitor and
  // released with this module; GPU, per-core and disk sampling are opt-in through their dedicated calls.
  class SystemStatsApi {
  public:
    explicit SystemStatsApi(ApiModuleContext& context) : m_context(context) {}
    ~SystemStatsApi();

    SystemStatsApi(const SystemStatsApi&) = delete;
    SystemStatsApi& operator=(const SystemStatsApi&) = delete;

    void bindTo(lua_State* L);

    // The host's system monitor, or nullptr when it is unavailable: either it failed to construct or
    // [system.monitor] is disabled, in which case latest() would serve zeros that a plugin could not
    // tell apart from a real idle reading.
    SystemMonitorService* runningMonitor() const;
    void retainCpuTemp();
    bool setGpuMonitoring(bool enabled);
    void retainCpuCores();
    [[nodiscard]] bool retainDiskPath(const std::string& path);

  private:
    ApiModuleContext& m_context;
    bool m_cpuTempRetained = false;
    bool m_gpuRetained = false;
    bool m_cpuCoresRetained = false;
    std::unordered_set<std::string> m_diskPaths;
  };

} // namespace scripting
