#pragma once

#include "shell/desktop/icons/desktop_folder.h"
#include "shell/desktop/icons/desktop_icon_layout.h"

#include <map>
#include <memory>

class Bar;
class ConfigService;
class PollSource;
class RenderContext;
class WaylandConnection;
struct PointerEvent;
struct wl_output;

struct DesktopIconSelection {
  wl_output* output;
  int x;
  int y;
  DesktopIconCell anchor;
  std::vector<DesktopFile> files;
};

class DesktopIcons {
public:
  DesktopIcons(WaylandConnection& wayland, RenderContext& renderer, ConfigService& config, const Bar& bar);
  ~DesktopIcons();

  PollSource& pollSource() { return m_folder; }
  void reconcile();
  void requestLayout();
  void requestRedraw();
  bool onPointerEvent(const PointerEvent& event);
  std::optional<DesktopIconSelection> selectForMenu(const PointerEvent& event);
  void open(wl_output* output, std::vector<DesktopFile> files);
  void renamed(const std::filesystem::path& from, const std::filesystem::path& to, DesktopIconCell cell);
  void created(wl_output* output, int x, int y, std::span<const std::filesystem::path> paths);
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
