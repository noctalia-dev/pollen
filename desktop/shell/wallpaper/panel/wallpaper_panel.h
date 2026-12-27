#pragma once

#include "render/codecs/thumbnail_service.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel.h"
#include "shell/wallpaper/panel/palette_picker.h"
#include "shell/wallpaper/panel/wallpaper_scanner.h"
#include "ui/controls/virtual_grid_view.h"

class Button;
class ConfigService;
class Flex;
class Input;
class Label;
class Segmented;
class WaylandConnection;

namespace pollen::desktop::theme {
  class ThemeService;
}

// The bar and Control Center host the same gallery. Scans and thumbnail
// decoding belong to the desktop, while the active gallery owns its bindings.
class WallpaperPicker final : public Tab, private VirtualGridAdapter {
public:
  static constexpr float kExtraWidth = 5 * Style::controlHeightSm;
  static constexpr float kMaxHeight = 13 * Style::controlHeightLg;
  static constexpr float kOptionsHeight = 2 * Style::controlHeightSm + Style::spaceSm + Style::spaceMd;
  float optionsHeight() const noexcept { return m_root ? m_root->paddingTop() : 0.0F; }
  float cardHeightLimit() const noexcept { return scaled(kMaxHeight - kOptionsHeight) + optionsHeight(); }

  WallpaperPicker(
      WaylandConnection* wayland, ConfigService* config, ThumbnailService* thumbnails, WallpaperScanner* scanner,
      pollen::desktop::theme::ThemeService* themeService
  );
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
  bool isParentTile(std::size_t index) const noexcept { return index == 0 && m_navStack.size() > 1; }
  std::string itemTooltip(std::size_t index) const override;
  std::unique_ptr<Flex> createOptions();
  void toggleOptions();
  void openRoot();
  // The palettes take the place of the pictures while they are being chosen.
  bool palettesShown() const;
  void showPalettes(bool show);
  void updatePalettes();
  void applyPaletteSource(PaletteSource source);
  void scan();
  void updateEntries();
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
  PalettePicker m_palettes;
  Renderer* m_renderer = nullptr;
  Flex* m_root = nullptr;
  Flex* m_options = nullptr;
  Segmented* m_paletteSource = nullptr;
  Segmented* m_themeMode = nullptr;
  Button* m_optionsButton = nullptr;
  Button* m_paletteButton = nullptr;
  Input* m_filter = nullptr;
  VirtualGridView* m_grid = nullptr;
  Label* m_status = nullptr;
  std::string m_connector;
  std::string m_current;
  std::vector<std::filesystem::path> m_navStack;
  std::vector<WallpaperEntry> m_visibleEntries;
  std::size_t m_sort = 0;
  bool m_flatten = false;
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
  std::optional<LayoutSize> fittedCardSize() const override {
    return LayoutSize{preferredWidth(), m_picker.cardHeightLimit()};
  }
  bool fitsContentHeight() const noexcept override { return true; }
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
