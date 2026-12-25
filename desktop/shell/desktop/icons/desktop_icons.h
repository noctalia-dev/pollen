#pragma once

#include "shell/desktop/icons/desktop_folder.h"

#include <map>
#include <memory>

class Bar;
class ConfigService;
class DesktopIconLayout;
class PollSource;
class RenderContext;
class WaylandConnection;
struct PointerEvent;
struct wl_output;

class DesktopIcons {
public:
  DesktopIcons(WaylandConnection& wayland, RenderContext& renderer, ConfigService& config, const Bar& bar);
  ~DesktopIcons();

  PollSource& pollSource() { return m_folder; }
  void reconcile();
  void requestLayout();
  void requestRedraw();
  bool onPointerEvent(const PointerEvent& event);
  void onBackgroundPointerEvent(wl_output* output, const PointerEvent& event);

private:
  struct Grid;
  void syncGrids();

  WaylandConnection& m_wayland;
  RenderContext& m_renderer;
  ConfigService& m_config;
  const Bar& m_bar;
  DesktopFolder m_folder;
  std::unique_ptr<DesktopIconLayout> m_layout;
  std::map<wl_output*, std::unique_ptr<Grid>> m_grids;
};
