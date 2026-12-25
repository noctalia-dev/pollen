#pragma once

#include "shell/desktop/icons/desktop_folder.h"
#include "shell/desktop/icons/desktop_icon_layout.h"
#include "shell/desktop/icons/desktop_previews.h"
#include "shell/wayland/file_drag.h"
#include "ui/popup_parent.h"

#include <map>
#include <memory>

class Bar;
class ConfigService;
class DesktopGroupPanel;
class PollSource;
class RenderContext;
class WaylandConnection;
struct PointerEvent;
struct wl_output;

struct DesktopIconSelection {
  wl_output* output;
  PopupAnchorRect menuAnchor;
  PopupAnchorRect iconBounds;
  DesktopIconCell anchor;
  std::vector<DesktopFile> files;
  std::optional<DesktopIconGroup> group;
};

class DesktopIcons {
public:
  DesktopIcons(WaylandConnection& wayland, RenderContext& renderer, ConfigService& config, const Bar& bar);
  ~DesktopIcons();

  PollSource& pollSource() { return m_folder; }
  DesktopGroupPanel& panel() { return *m_panel; }
  void reconcile();
  void requestLayout();
  void requestRedraw();
  bool onPointerEvent(const PointerEvent& event);
  bool hasPointerPress() const;
  bool canArrange(wl_output* output) const;
  void arrangeByName(wl_output* output);
  void ungroup(const DesktopIconSelection& selection);
  void navigate(wl_output* output, KeybindAction action);
  std::optional<DesktopIconSelection> keyboardSelection(wl_output* output);
  std::optional<DesktopIconSelection> selectForMenu(const PointerEvent& event);
  void open(wl_output* output, std::vector<DesktopFile> files);
  void renamed(const std::filesystem::path& from, const std::filesystem::path& to, DesktopIconCell cell);
  void created(wl_output* output, int x, int y, std::span<const std::filesystem::path> paths);
  void onBackgroundPointerEvent(wl_output* output, const PointerEvent& event);
  std::optional<FileDrag::Point> dropPoint(wl_surface* surface, float x, float y) const;
  void previewDrag(std::optional<FileDrag::Point> point);
  void endDrag(bool dropped);

private:
  friend class DesktopGroupPanel;
  struct Grid;
  void syncGrids();
  void detach(const DesktopIconSelection& selection, std::size_t index, FileDrag::Point drop);

  WaylandConnection& m_wayland;
  RenderContext& m_renderer;
  ConfigService& m_config;
  const Bar& m_bar;
  DesktopFolder m_folder;
  DesktopPreviews m_previews;
  std::unique_ptr<DesktopIconLayout> m_layout;
  std::map<wl_output*, std::unique_ptr<Grid>> m_grids;
  std::unique_ptr<DesktopGroupPanel> m_panel;
};
