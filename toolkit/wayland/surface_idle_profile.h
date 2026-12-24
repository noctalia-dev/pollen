#pragma once

#include <cstdint>
#include <string>
#include <vector>

class Surface;

struct SurfaceIdleProfileEntry {
  std::string label;
  std::uint64_t requestUpdate = 0;
  std::uint64_t requestUpdateOnly = 0;
  std::uint64_t requestLayout = 0;
  std::uint64_t requestRedraw = 0;
  std::uint64_t queuedFrameWork = 0;
  std::uint64_t processedFrameWork = 0;
  std::uint64_t queuedRenders = 0;
  std::uint64_t processedQueuedRenders = 0;
  std::uint64_t prepareCallbacks = 0;
  std::uint64_t frameTicks = 0;
  std::uint64_t animationTicks = 0;
  std::uint64_t updateCallbacks = 0;
  std::uint64_t renders = 0;
  double prepareMs = 0.0;
  double frameTickMs = 0.0;
  double animationMs = 0.0;
  double updateMs = 0.0;
  double renderMs = 0.0;
};

struct SurfaceIdleProfileSnapshot {
  SurfaceIdleProfileEntry total;
  std::vector<SurfaceIdleProfileEntry> surfaces;
};

enum class SurfaceProfileEvent : std::uint8_t {
  RequestUpdate,
  RequestUpdateOnly,
  RequestLayout,
  RequestRedraw,
  QueueFrameWork,
  ProcessFrameWork,
  QueueRender,
  ProcessQueuedRender,
  PrepareCallback,
  FrameTick,
  AnimationTick,
  UpdateCallback,
  Render,
};

// Counts the work of every surface while <envPrefix>_IDLE_PROFILE is on, and does nothing otherwise.
void recordSurfaceProfileEvent(const Surface& surface, SurfaceProfileEvent event, double ms = 0.0);

// Returns what was counted since the last call and starts over.
[[nodiscard]] SurfaceIdleProfileSnapshot takeSurfaceIdleProfile();
