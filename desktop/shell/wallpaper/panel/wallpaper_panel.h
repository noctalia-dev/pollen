#pragma once

#include "core/files/file_chooser.h"
#include "render/codecs/thumbnail_service.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel.h"
#include "shell/wallpaper/panel/wallpaper_scanner.h"
#include "ui/controls/virtual_grid_view.h"

class Button;
class ConfigService;
class Flex;
class Input;
class Label;
class WaylandConnection;
class WallpaperMosaic;

namespace pollen::desktop::theme {
  class ThemeService;
}

// The bar and Control Center host the same gallery. Scans and thumbnail
// decoding belong to the desktop, while the active gallery owns its bindings.
class WallpaperPicker final : public Tab, private VirtualGridAdapter {
public:
  static constexpr float kExtraWidth = 5 * Style::controlHeightSm;
  static constexpr float kMaxHeight = 13 * Style::controlHeightLg;

  WallpaperPicker(
      WaylandConnection* wayland, ConfigService* config, ThumbnailService* thumbnails, WallpaperScanner* scanner,
      pollen::desktop::theme::ThemeService* themeService
  );
  void setFullscreen(bool fullscreen) { m_fullscreen = fullscreen; }
  std::unique_ptr<Flex> createHeaderActions() override;
  std::unique_ptr<Flex> create() override;
  const ScrollView* sizingScroll() const noexcept override { return m_grid ? &m_grid->scrollView() : nullptr; }
  float scrollContentHeight() const noexcept override { return m_grid ? m_grid->virtualHeight() : 0.0F; }
  void setActive(bool active) override;
  void onClose() override;
  bool handleKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit) override;
  InputArea* initialFocusArea() const;

private:
  void doLayout(Renderer& renderer, float width, float height) override;
  void doUpdate(Renderer& renderer) override;
  std::size_t itemCount() const override { return m_visibleEntries.size(); }
  std::unique_ptr<Node> createTile() override;
  void bindTile(Node& node, std::size_t index, ItemState state) override;
  void onActivate(std::size_t index) override;
  std::unique_ptr<Flex> createToolbar();
  std::unique_ptr<Flex> createOptions();
  void updateCaption();
  void openFolder();
  void restoreFolder();
  void scan();
  void updateEntries(bool filtering = false);
  void applyColorWallpaper();
  void applyWallpaperPath(const std::string& path);
  std::filesystem::path rootDirectoryForSelection() const;
  std::filesystem::path activeDirectoryForSelection() const;
  std::string currentWallpaperPathForSelection() const;
  std::vector<std::string> allMonitorConnectors() const;
  std::optional<Color> selectedFillColor() const;

  WaylandConnection* m_wayland;
  ConfigService* m_config;
  ThumbnailService* m_thumbnails;
  WallpaperScanner* m_scanner;
  pollen::desktop::theme::ThemeService* m_themeService;
  Renderer* m_renderer = nullptr;
  Flex* m_root = nullptr;
  Flex* m_options = nullptr;
  Button* m_folder = nullptr;
  Button* m_up = nullptr;
  Input* m_filter = nullptr;
  VirtualGridView* m_grid = nullptr;
  bool m_fullscreen = false;
  WallpaperMosaic* m_mosaic = nullptr;
  bool m_compact = false;
  Button* m_color = nullptr;
  Flex* m_stage = nullptr;

  Label* m_status = nullptr;
  FileChooser m_chooser;
  std::string m_connector;
  std::string m_current;
  std::vector<std::filesystem::path> m_navStack;
  std::vector<WallpaperEntry> m_visibleEntries;
  std::size_t m_sort = 0;
  bool m_flatten = false;
  bool m_showNames = true;
  bool m_pendingUpload = false;
  ThumbnailService::Subscription m_thumbnailPendingSub;
};

class WallpaperPanel final : public Panel {
public:
  WallpaperPanel(
      WaylandConnection* wayland, ConfigService* config, ThumbnailService* thumbnails, WallpaperScanner* scanner,
      pollen::desktop::theme::ThemeService* themeService
  )
      : m_config(config), m_picker(wayland, config, thumbnails, scanner, themeService) {}
  void create() override;
  void onOpen(std::string_view) override { m_picker.setActive(true); }
  void onClose() override;
  bool handleGlobalKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit, bool) override {
    return m_picker.handleKey(sym, modifiers, pressed, preedit);
  }
  float preferredWidth() const override { return scaled(control_center::kBaseWidth + WallpaperPicker::kExtraWidth); }
  float preferredHeight() const override { return scaled(WallpaperPicker::kMaxHeight); }
  bool hasDecoration() const override { return panelPlacement() != PanelPlacement::Fullscreen; }
  bool fitsContentHeight() const noexcept override { return hasDecoration(); }
  float measureContentHeight(Renderer&, float) override;
  PanelPlacement panelPlacement() const noexcept override;
  LayerShellKeyboard keyboardMode() const override { return LayerShellKeyboard::Exclusive; }
  InputArea* initialFocusArea() const override { return m_picker.initialFocusArea(); }

private:
  void doLayout(Renderer& renderer, float width, float height) override;
  void doUpdate(Renderer& renderer) override { m_picker.update(renderer); }
  ConfigService* m_config;
  WallpaperPicker m_picker;
  Flex* m_host = nullptr;
};
