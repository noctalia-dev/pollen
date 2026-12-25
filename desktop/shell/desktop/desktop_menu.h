#pragma once

#include "ui/controls/context_menu_popup.h"

#include <memory>
#include <unordered_map>

class ConfigService;
class ClipboardService;
class DesktopIcons;
class DesktopNameDialog;
struct DesktopIconSelection;
class DesktopWidgetsController;
class LayerSurface;
class PanelManager;

class DesktopMenu {
public:
  DesktopMenu(
      WaylandConnection& wayland, RenderContext& renderer, ConfigService& config, PanelManager& panels,
      DesktopWidgetsController& widgets, ClipboardService& clipboard
  );
  ~DesktopMenu();

  void onOutputChange();
  bool onKeyboardEvent(const KeyboardEvent& event);
  bool onPointerEvent(const PointerEvent& event, DesktopIcons& icons);

private:
  void open(wl_output* output, LayerSurface& parent, const PointerEvent& event, DesktopIcons& icons);
  void paste(DesktopIcons& icons, wl_output* output, int x, int y);

  void openIcons(DesktopIcons& icons, DesktopIconSelection selection, std::uint32_t serial);
  void show(
      wl_output* output, LayerSurface& parent, std::uint32_t serial, int x, int y,
      std::vector<ContextMenuControlEntry> entries
  );

  WaylandConnection& m_wayland;
  ConfigService& m_config;
  PanelManager& m_panels;
  DesktopWidgetsController& m_widgets;
  ClipboardService& m_clipboard;
  bool m_pasting = false;
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
  std::unordered_map<wl_output*, std::unique_ptr<LayerSurface>> m_inputs;
  ContextMenuPopup m_menu;
  std::unique_ptr<DesktopNameDialog> m_nameDialog;
};
