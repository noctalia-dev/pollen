#pragma once

#include "core/frame_rate_limiter.h"
#include "shell/control_center/tab.h"

#include <chrono>
#include <string>
#include <vector>

class Flex;
class Glyph;
class Graph;
class Label;
class ProgressBar;
class SystemMonitorService;

class SystemTab : public Tab {
public:
  explicit SystemTab(SystemMonitorService* monitor);
  ~SystemTab() override;

  std::unique_ptr<Flex> create() override;
  void onClose() override;
  void setActive(bool active) override;
  void onFrameTick(float deltaMs, Renderer& renderer) override;

private:
  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;

  void retainStats(bool retain);
  void updateGraphs(Renderer& renderer);
  void syncLabels();
  float scrollProgressForSample(std::chrono::steady_clock::time_point sampledAt) const;

  SystemMonitorService* m_monitor;
  bool m_active = false;
  bool m_statsRetained = false;
  bool m_graphInitialized = false;
  float m_scrollProgress = 1.0F;
  std::chrono::steady_clock::time_point m_lastSampleAt;
  std::chrono::steady_clock::time_point m_lastGraphSampleAt;
  FrameRateLimiter m_redrawLimiter{std::chrono::milliseconds{200}};

  double m_cpuTempMin = 30.0;
  double m_cpuTempMax = 80.0;
  double m_gpuTempMin = 30.0;
  double m_gpuTempMax = 80.0;
  double m_netPeak = 0.0;

  Flex* m_root = nullptr;

  Graph* m_cpuGraph = nullptr;
  Graph* m_ramGraph = nullptr;
  Graph* m_gpuGraph = nullptr;
  Graph* m_netGraph = nullptr;

  Flex* m_cpuCard = nullptr;
  Flex* m_ramCard = nullptr;
  Flex* m_gpuCard = nullptr;
  Flex* m_netCard = nullptr;

  Glyph* m_cpuPctIcon = nullptr;
  Label* m_cpuPctLabel = nullptr;
  Glyph* m_cpuTempIcon = nullptr;
  Label* m_cpuTempLabel = nullptr;
  Flex* m_gpuTempGroup = nullptr;
  Glyph* m_gpuTempIcon = nullptr;
  Label* m_gpuTempLabel = nullptr;
  Flex* m_gpuUsageGroup = nullptr;
  Glyph* m_gpuUsageIcon = nullptr;
  Label* m_gpuUsageLabel = nullptr;
  Flex* m_gpuVramGroup = nullptr;
  Glyph* m_gpuVramIcon = nullptr;
  Label* m_gpuVramLabel = nullptr;
  Glyph* m_ramIcon = nullptr;
  Label* m_ramLabel = nullptr;
  Glyph* m_rxIcon = nullptr;
  Label* m_rxLabel = nullptr;
  Glyph* m_txIcon = nullptr;
  Label* m_txLabel = nullptr;

  Label* m_uptime = nullptr;
  Label* m_gpuEmpty = nullptr;
  struct Disk {
    std::string path;
    Label* mount = nullptr;
    Label* usage = nullptr;
    ProgressBar* bar = nullptr;
  };
  std::vector<Disk> m_disks;
};
