#include "wayland/surface_idle_profile.h"

#include "core/application_identity.h"
#include "util/sys_utils.h"
#include "wayland/surface.h"

#include <format>
#include <typeinfo>
#include <unordered_map>
#include <utility>

namespace {

  bool idleProfileEnabled() {
    static const bool enabled = SysUtils::isEnvFlagOn(applicationEnvVar("IDLE_PROFILE").c_str());
    return enabled;
  }

  struct SurfaceProfileState {
    SurfaceIdleProfileEntry total;
    std::unordered_map<const Surface*, SurfaceIdleProfileEntry> surfaces;
  };

  SurfaceProfileState& surfaceProfileState() {
    static SurfaceProfileState state;
    return state;
  }

  void addSurfaceProfileEvent(SurfaceIdleProfileEntry& entry, SurfaceProfileEvent event, double ms) {
    switch (event) {
    case SurfaceProfileEvent::RequestUpdate:
      ++entry.requestUpdate;
      break;
    case SurfaceProfileEvent::RequestUpdateOnly:
      ++entry.requestUpdateOnly;
      break;
    case SurfaceProfileEvent::RequestLayout:
      ++entry.requestLayout;
      break;
    case SurfaceProfileEvent::RequestRedraw:
      ++entry.requestRedraw;
      break;
    case SurfaceProfileEvent::QueueFrameWork:
      ++entry.queuedFrameWork;
      break;
    case SurfaceProfileEvent::ProcessFrameWork:
      ++entry.processedFrameWork;
      break;
    case SurfaceProfileEvent::QueueRender:
      ++entry.queuedRenders;
      break;
    case SurfaceProfileEvent::ProcessQueuedRender:
      ++entry.processedQueuedRenders;
      break;
    case SurfaceProfileEvent::PrepareCallback:
      ++entry.prepareCallbacks;
      entry.prepareMs += ms;
      break;
    case SurfaceProfileEvent::FrameTick:
      ++entry.frameTicks;
      entry.frameTickMs += ms;
      break;
    case SurfaceProfileEvent::AnimationTick:
      ++entry.animationTicks;
      entry.animationMs += ms;
      break;
    case SurfaceProfileEvent::UpdateCallback:
      ++entry.updateCallbacks;
      entry.updateMs += ms;
      break;
    case SurfaceProfileEvent::Render:
      ++entry.renders;
      entry.renderMs += ms;
      break;
    }
  }

} // namespace

void recordSurfaceProfileEvent(const Surface& surface, SurfaceProfileEvent event, double ms) {
  if (!idleProfileEnabled()) {
    return;
  }

  auto& state = surfaceProfileState();
  addSurfaceProfileEvent(state.total, event, ms);

  auto& entry = state.surfaces[&surface];
  if (entry.label.empty()) {
    entry.label = std::format(
        "{}@{:x} {}x{}", typeid(surface).name(), reinterpret_cast<std::uintptr_t>(&surface), surface.width(),
        surface.height()
    );
  }
  addSurfaceProfileEvent(entry, event, ms);
}

SurfaceIdleProfileSnapshot takeSurfaceIdleProfile() {
  auto state = std::exchange(surfaceProfileState(), {});
  SurfaceIdleProfileSnapshot snapshot{.total = std::move(state.total), .surfaces = {}};
  snapshot.surfaces.reserve(state.surfaces.size());
  for (auto& [surface, entry] : state.surfaces) {
    snapshot.surfaces.push_back(std::move(entry));
  }
  return snapshot;
}
