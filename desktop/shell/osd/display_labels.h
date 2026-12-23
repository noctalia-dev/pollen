#pragma once

#include "core/timer_manager.h"
#include "shell/wayland/layer_surface.h"

#include <memory>
#include <vector>

class IpcService;
class RenderContext;
class WaylandConnection;

class DisplayLabels {
public:
  void registerIpc(IpcService& ipc, WaylandConnection& wayland, RenderContext& render);
  void hide();

private:
  struct Badge {
    std::unique_ptr<Node> card;
    std::unique_ptr<LayerSurface> surface;
  };
  std::vector<Badge> m_badges;
  Timer m_timeout;
};
