#pragma once

#include "shell/wayland/layer_surface.h"
#include "ui/signal.h"

#include <array>
#include <functional>
#include <unordered_map>

class ConfigService;
struct PointerEvent;

class ScreenFrame {
public:
  // Receives the output and the pointer position within it.
  using RightClickCallback = std::function<void(wl_output*, float, float)>;

  void initialize(WaylandConnection& wayland, ConfigService* config, RenderContext* renderContext);
  void setRightClickCallback(RightClickCallback callback) { m_rightClickCallback = std::move(callback); }
  void onOutputChange();
  void setDesktopEditing(bool editing);
  void onConfigReload();
  void requestRedraw();
  bool onPointerEvent(const PointerEvent& event);

private:
  struct Edge {
    Edge(WaylandConnection& wayland, std::uint32_t anchor);
    Node root;
    LayerSurface surface;
  };
  struct Frame {
    explicit Frame(WaylandConnection& wayland);
    std::array<Edge, 4> edges; // top, bottom, left, right
  };

  WaylandConnection* m_wayland = nullptr;
  ConfigService* m_config = nullptr;
  RenderContext* m_renderContext = nullptr;
  std::unordered_map<wl_output*, Frame> m_frames;
  bool m_desktopEditing = false;
  RightClickCallback m_rightClickCallback;
  Signal<>::ScopedConnection m_paletteConn;
};
