#pragma once

#include "shell/wayland/layer_surface.h"
#include "ui/signal.h"

#include <unordered_map>

class ConfigService;

class ScreenFrame {
public:
  void initialize(WaylandConnection& wayland, ConfigService* config, RenderContext* renderContext);
  void onOutputChange();
  void onConfigReload();
  void requestRedraw();

private:
  struct Frame {
    Frame(WaylandConnection& wayland, RenderContext* renderContext);
    Node root;
    LayerSurface surface;
  };

  WaylandConnection* m_wayland = nullptr;
  ConfigService* m_config = nullptr;
  RenderContext* m_renderContext = nullptr;
  std::unordered_map<wl_output*, Frame> m_frames;
  Signal<>::ScopedConnection m_paletteConn;
};
