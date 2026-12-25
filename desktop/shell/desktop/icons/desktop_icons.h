#pragma once

#include "shell/desktop/icons/desktop_folder.h"

#include <memory>

class ConfigService;
class PollSource;
class RenderContext;
class WaylandConnection;
struct PointerEvent;

class DesktopIcons {
public:
  DesktopIcons(WaylandConnection& wayland, RenderContext& renderer, ConfigService& config);
  ~DesktopIcons();

  PollSource& pollSource() { return m_folder; }
  void reconcile();
  void requestLayout();
  void requestRedraw();
  bool onPointerEvent(const PointerEvent& event);

private:
  struct Grid;
  void syncGrid();

  WaylandConnection& m_wayland;
  RenderContext& m_renderer;
  ConfigService& m_config;
  DesktopFolder m_folder;
  std::unique_ptr<Grid> m_grid;
};
