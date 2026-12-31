#pragma once

#include "core/timer_manager.h"
#include "shell/control_center/brightness_adjustment.h"
#include "shell/control_center/control_center_services.h"
#include "shell/control_center/home_controls.h"
#include "shell/control_center/tab.h"
#include "ui/item_state.h"
#include "ui/signal.h"

#include <array>
#include <cstdint>
#include <functional>
#include <unordered_set>
#include <utility>
#include <vector>

class ScrollView;
class Glyph;
class Image;
class InputArea;
class Separator;
class Slider;

class HomeTab : public Tab {
public:
  HomeTab(const ControlCenterServices& services, control_center::TabTitle title)
      : m_services(services), m_tabTitle(std::move(title)), m_adjustment(services.brightness) {}

  std::unique_ptr<Flex> create() override;
  bool dragging() const;
  bool compact() const;
  void onFrameTick(float deltaMs, Renderer& renderer) override;
  void setActive(bool active) override;
  void onClose() override;

private:
  struct Overlay {
    Node* content = nullptr;
    Node* controls = nullptr;
    bool revealed = false;
    std::function<void(float)> move; // motion alongside the crossfade, from 0 to 1
    std::uint32_t revealAnimId = 0;
    void reveal(bool show);
  };

  enum LevelId : std::size_t { Speaker, Microphone, Brightness, LevelCount };

  struct Level {
    Button* icon = nullptr;
    Slider* slider = nullptr;
    Button* details = nullptr;
    Separator* divider = nullptr;
  };

  struct Picture {
    Image* image = nullptr;
    Glyph* fallback = nullptr;
    void load(Renderer& renderer, const std::string& path);
  };

  struct View {
    Flex* root = nullptr;
    ScrollView* left = nullptr;
    ScrollView* right = nullptr;
    Node* divider = nullptr;
    Flex* empty = nullptr;
    Flex* preview = nullptr;
    Image* wallpaper = nullptr;
    InputArea* wallpaperLink = nullptr;
    Flex* wallpaperBadge = nullptr;
    Glyph* wallpaperIcon = nullptr;
    Flex* batteryRow = nullptr;
    Glyph* batteryGlyph = nullptr;
    Label* batteryPercent = nullptr;
    Label* batteryDetail = nullptr;
    Glyph* weatherGlyph = nullptr;
    Label* temperature = nullptr;
    Label* conditions = nullptr;
    Label* time = nullptr;
    Label* date = nullptr;
    Label* event = nullptr;
    Label* eventTime = nullptr;
    Label* uptime = nullptr;
    std::array<Label*, 3> usage{};
    Picture avatar;
    Button* avatarEdit = nullptr;
    Picture art;
    Label* title = nullptr;
    Label* artist = nullptr;
    Button* previous = nullptr;
    Button* play = nullptr;
    Button* next = nullptr;
    Flex* mediaCard = nullptr;
    Flex* track = nullptr;
    Overlay playback;
    std::array<Level, LevelCount> levels{};
    std::vector<std::pair<Flex*, InputArea*>> links;
  };

  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  std::unique_ptr<Node> createCard(control_center::HomeCard card);
  std::unique_ptr<Flex> clockCard();
  std::unique_ptr<Flex> calendarCard();
  std::unique_ptr<Flex> profileCard();
  void layoutClock(Renderer& renderer);
  void syncWallpaper(Renderer& renderer);
  void syncCalendar(const char* timeFormat);
  std::unique_ptr<Flex> media();
  std::unique_ptr<Flex> systemSummary();
  std::unique_ptr<Flex> levelRow(LevelId id);
  const BrightnessDisplay* currentDisplay() const;
  std::unique_ptr<Flex> picture(Picture& slot, const char* fallback, float size, float radius);
  bool visible(std::string_view tab) const { return !m_tabTitle(tab).empty(); }
  InputArea* link(Flex& row, std::string_view tab, std::vector<ItemPart> parts, ColorSpec restFill = clearColorSpec());
  InputArea& link(Flex& row, std::function<void()> open, std::vector<ItemPart> parts, ColorSpec restFill);
  void syncGlance();
  void syncUptime();
  void syncMedia(Renderer& renderer);
  void placePlayback(float progress);
  void syncLevels();

  ControlCenterServices m_services;
  control_center::TabTitle m_tabTitle;
  control_center::BrightnessAdjustment m_adjustment;
  View m_view;
  bool m_active = false;
  bool m_syncingLevels = false;
  Timer m_clockTimer;
  Signal<>::ScopedConnection m_wallpaperChanged;
  control_center::HomeControls m_controls;
  std::unordered_set<std::string> m_downloads;
  std::shared_ptr<void> m_lifetime = std::make_shared<int>(0);
};
