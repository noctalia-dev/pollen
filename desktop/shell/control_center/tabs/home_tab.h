#pragma once

#include "config/config_types.h"
#include "core/timer_manager.h"
#include "shell/control_center/control_center_services.h"
#include "shell/control_center/shortcut_registry.h"
#include "shell/control_center/tab.h"
#include "ui/item_state.h"

#include <array>
#include <unordered_set>
#include <vector>

class Box;
class Glyph;
class Image;
class InputArea;
class Slider;

class HomeTab : public Tab {
public:
  explicit HomeTab(const ControlCenterServices& services) : m_services(services) {}

  std::unique_ptr<Flex> create() override;
  bool dragging() const;
  void onFrameTick(float deltaMs, Renderer& renderer) override;
  void setActive(bool active) override;
  void onClose() override;

private:
  struct Overlay {
    Node* content = nullptr;
    Node* controls = nullptr;
    bool revealed = false;
    void reveal(bool show);
  };

  struct Level {
    Overlay overlay;
    Button* icon = nullptr;
    Slider* slider = nullptr;
    Label* value = nullptr;
  };

  struct Tile {
    std::unique_ptr<Shortcut> shortcut;
    Button* button = nullptr;
    Label* label = nullptr;
    std::optional<bool> active;
  };

  struct Picture {
    Image* image = nullptr;
    Glyph* fallback = nullptr;
    std::string source;
    void load(Renderer& renderer, const std::string& path);
  };

  struct View {
    Flex* root = nullptr;
    Flex* preview = nullptr;
    Image* wallpaper = nullptr;
    Flex* wallpaperBadge = nullptr;
    Glyph* emptyWallpaper = nullptr;
    Label* time = nullptr;
    Label* date = nullptr;
    Label* event = nullptr;
    Label* eventTime = nullptr;
    Flex* eventRow = nullptr;
    Flex* unreadBadge = nullptr;
    Label* unreadCount = nullptr;
    Label* summary = nullptr;
    Label* site = nullptr;
    Label* detail = nullptr;
    Label* age = nullptr;
    Label* uptime = nullptr;
    std::array<Label*, 3> usage{};
    Picture avatar;
    Picture art;
    Label* title = nullptr;
    Label* artist = nullptr;
    Button* previous = nullptr;
    Button* play = nullptr;
    Button* next = nullptr;
    Flex* mediaCard = nullptr;
    Node* blurredTrack = nullptr;
    Overlay playback;
    std::array<Level, 2> levels{};
    std::vector<std::pair<Flex*, InputArea*>> links;
  };

  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  std::unique_ptr<Flex> glance();
  std::unique_ptr<Flex> controls();
  std::unique_ptr<Flex> shortcuts();
  std::unique_ptr<Flex> media();
  std::unique_ptr<Flex> levelRow(std::size_t index);
  std::unique_ptr<Flex> picture(Picture& slot, const char* fallback, float size, float radius);
  bool visible(std::string_view tab) const;
  bool narrow() const;
  InputArea* link(Flex& row, std::string_view tab, std::vector<ItemPart> parts, ColorSpec restFill = clearColorSpec());
  void syncGlance();
  void syncUptime();
  void syncMedia(Renderer& renderer);
  void syncLevels();
  void syncShortcuts();

  ControlCenterServices m_services;
  View m_view;
  bool m_active = false;
  bool m_syncingLevels = false;
  Timer m_clockTimer;
  std::vector<Tile> m_tiles;
  PluginsConfig m_plugins;
  std::size_t m_page = 0;
  std::unordered_set<std::string> m_downloads;
  std::shared_ptr<void> m_lifetime = std::make_shared<int>(0);
};
