#pragma once

#include "ui/controls/context_menu_popup.h"

#include <memory>
#include <unordered_map>

class ConfigService;
class DesktopIcons;
class DesktopWidgetsController;
class LayerSurface;
class PanelManager;

class DesktopMenu {
public:
  DesktopMenu(
      WaylandConnection& wayland, RenderContext& renderer, ConfigService& config, PanelManager& panels,
      DesktopWidgetsController& widgets
  );
  ~DesktopMenu();

  void onOutputChange();
  bool onPointerEvent(const PointerEvent& event, DesktopIcons& icons);

private:
  void open(wl_output* output, LayerSurface& parent, const PointerEvent& event);

  WaylandConnection& m_wayland;
  ConfigService& m_config;
  PanelManager& m_panels;
  DesktopWidgetsController& m_widgets;
  std::unordered_map<wl_output*, std::unique_ptr<LayerSurface>> m_inputs;
  ContextMenuPopup m_menu;
};
