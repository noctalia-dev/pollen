#pragma once

#include "core/input/keybind_action.h"
#include "shell/wayland/file_drag.h"
#include "ui/controls/context_menu_popup.h"

#include <array>
#include <memory>
#include <unordered_map>
#include <utility>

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
      DesktopWidgetsController& widgets, ClipboardService& clipboard, DesktopIcons& icons
  );
  ~DesktopMenu();

  void onOutputChange();
  bool onKeyboardEvent(const KeyboardEvent& event);
  bool onPointerEvent(const PointerEvent& event);

private:
  enum class FileAction : std::int32_t { Open, Reveal, Cut, Copy, Rename, Trash, Properties, Ungroup };
  static constexpr std::array fileShortcuts{
      std::pair{KeybindAction::Validate, FileAction::Open}, std::pair{KeybindAction::Copy, FileAction::Copy},
      std::pair{KeybindAction::Cut, FileAction::Cut},       std::pair{KeybindAction::Rename, FileAction::Rename},
      std::pair{KeybindAction::Delete, FileAction::Trash},
  };

  void perform(FileAction action, DesktopIconSelection selection);
  void resizeIcons(const PointerEvent& event);
  std::optional<FileDrag::Point> desktopPoint(wl_surface* surface, float x, float y) const;
  void openBackground(wl_output* output, LayerSurface& parent, std::uint32_t serial, PopupAnchorRect anchor);
  void handleDrop(FileDrag::Drop drop, std::shared_ptr<const ClipboardFiles> files);
  void paste(
      wl_output* output, int x, int y, std::shared_ptr<const ClipboardFiles> selection, FileTransferAction action,
      bool drop
  );

  void openIcons(DesktopIconSelection selection, std::uint32_t serial);
  void show(
      wl_output* output, LayerSurface& parent, std::uint32_t serial, PopupAnchorRect anchor,
      std::vector<ContextMenuControlEntry> entries
  );

  WaylandConnection& m_wayland;
  ConfigService& m_config;
  PanelManager& m_panels;
  DesktopWidgetsController& m_widgets;
  ClipboardService& m_clipboard;
  DesktopIcons& m_icons;
  float m_iconScroll = 0.0F;
  bool m_pasting = false;
  std::shared_ptr<const ClipboardFiles> m_pendingDrop;
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
  std::unordered_map<wl_output*, std::unique_ptr<LayerSurface>> m_inputs;
  ContextMenuPopup m_menu;
  std::unique_ptr<DesktopNameDialog> m_nameDialog;
};
