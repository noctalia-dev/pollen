#pragma once

#include "render/animation/animation_manager.h"
#include "shell/wayland/layer_surface.h"
#include "ui/controls/box.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
class RenderContext;
class WaylandConnection;

/// Click-through fullscreen fade to black. Activity can cancel the fade, not a lock handoff.
class IdleGraceOverlay {
public:
  IdleGraceOverlay() = default;
  ~IdleGraceOverlay() = default;

  IdleGraceOverlay(const IdleGraceOverlay&) = delete;
  IdleGraceOverlay& operator=(const IdleGraceOverlay&) = delete;

  void initialize(WaylandConnection& wayland, RenderContext* renderContext);
  void onOutputChange();

  /// Completes immediately if there are no surfaces or another lock already holds the overlay.
  void show(std::chrono::milliseconds fadeIn, std::function<void()> onFadeComplete = {});
  void holdOpaque();
  bool holding() const noexcept { return m_phase == Phase::Held; }
  void hide();

private:
  enum class Phase { Hidden, Fading, Held };

  struct Instance {
    Instance(WaylandConnection& wayland, RenderContext* renderContext);
    AnimationManager animations;
    std::unique_ptr<Box> dim;
    LayerSurface surface;
    bool fading = false;
  };

  void syncOutputs(std::chrono::milliseconds fadeIn);
  void completeIfReady();

  WaylandConnection* m_wayland = nullptr;
  RenderContext* m_renderContext = nullptr;
  std::unordered_map<wl_output*, Instance> m_instances;
  Phase m_phase = Phase::Hidden;
  std::function<void()> m_onAllFadesComplete;
};
