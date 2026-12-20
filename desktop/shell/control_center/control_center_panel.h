#pragma once

#include "render/animation/animation_manager.h"
#include "shell/control_center/control_center_services.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/audio_tab.h"
#include "shell/control_center/tabs/bluetooth_tab.h"
#include "shell/control_center/tabs/calendar_tab.h"
#include "shell/control_center/tabs/home_tab.h"
#include "shell/control_center/tabs/media_tab.h"
#include "shell/control_center/tabs/monitor_tab.h"
#include "shell/control_center/tabs/network_tab.h"
#include "shell/control_center/tabs/notifications_tab.h"
#include "shell/control_center/tabs/power_tab.h"
#include "shell/control_center/tabs/system_tab.h"
#include "shell/control_center/tabs/weather_tab.h"
#include "shell/panel/panel.h"
#include "ui/controls/scroll_view.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

class BluetoothAgent;
class BluetoothService;
class BrightnessService;
class Button;
class CompositorPlatform;
class ConfigService;
class DependencyService;
class EasyEffectsService;
class Flex;
class HttpClient;
class IdleInhibitor;
class IpcService;
class InputArea;
class MprisService;
class Node;
class RovingListNavHost;
class NetworkSecretAgent;
class INetworkService;
class GammaService;
class NotificationManager;
class PipeWireService;
class PipeWireSpectrum;
class PowerProfilesService;
class ScreenTimeService;
class SystemMonitorService;
class CalendarService;
class UPowerService;
class Wallpaper;
class WeatherService;
class ClipboardService;

namespace noctalia::theme {
  class ThemeService;
}
namespace scripting {
  class ScriptApiContext;
}

class AccountsService;
class ThumbnailService;

class ControlCenterPanel : public Panel {
public:
  explicit ControlCenterPanel(const ControlCenterServices& services);

  // Tabs the user may hide from the Settings GUI (every tab except Home).
  // Keys match the [control_center] hidden_tabs entries.
  struct TabCatalogEntry {
    std::string_view key;
    std::string_view titleKey;
  };
  static std::vector<TabCatalogEntry> hideableTabCatalog();

  // Tabs a launcher row can jump straight to right now (feature-available and not
  // hidden via [control_center] hidden_tabs), excluding Home.
  struct LauncherTabEntry {
    std::string_view key;
    std::string_view titleKey;
    std::string_view glyph;
  };
  std::vector<LauncherTabEntry> visibleTabsForLauncher() const;

  void create() override;
  void onFrameTick(float deltaMs, Renderer& renderer) override;
  void onOpen(std::string_view context) override;
  void onClose() override;
  bool dismissTransientUi() override;
  bool isContextActive(std::string_view context) const override;
  bool handleGlobalButton(std::uint32_t button, bool pressed) override;
  bool handleGlobalKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit, bool repeat) override;
  bool deferExternalRefresh() const override;
  bool deferPointerRelayout() const override;
  float preferredWidth() const override;
  float preferredHeight() const override;
  std::optional<LayoutSize> fittedCardSize() const override;
  bool hasOutgoingView() const noexcept override { return m_outgoing != nullptr; }
  bool fitsContentHeight() const noexcept override;
  float measureContentHeight(Renderer& renderer, float contentWidth) override;
  PanelPlacement panelPlacement() const noexcept override;

private:
  void onPanelCardOpacityChanged(float opacity) override;
  void doLayout(Renderer& renderer, float width, float height) override;
  void doUpdate(Renderer& renderer) override;

  enum class TabId : std::uint8_t {
    Home,
    Wallpaper,
    Media,
    Audio,
    Monitor,
    System,
    Network,
    Bluetooth,
    Weather,
    Calendar,
    Notifications,
    ScreenTime,
    Power,
    Count,
  };

  struct TabMeta {
    TabId id;
    const char* key;
    const char* titleKey;
    const char* glyph;
  };

  static constexpr std::size_t kTabCount = static_cast<std::size_t>(TabId::Count);
  static constexpr std::array<TabMeta, kTabCount> kTabs{{
      {TabId::Home, "home", "control-center.tabs.home", "home"},
      {TabId::Wallpaper, "wallpaper", "wallpaper.panel.title", "photo"},
      {TabId::Media, "media", "control-center.tabs.media", "disc"},
      {TabId::Audio, "audio", "control-center.tabs.audio", "volume"},
      {TabId::Monitor, "monitor", "control-center.tabs.monitor", "device-desktop"},
      {TabId::System, "system", "control-center.tabs.system", "activity-heartbeat"},
      {TabId::Power, "power", "control-center.tabs.power", "battery-charging-2"},
      {TabId::Network, "network", "control-center.tabs.network", "wifi"},
      {TabId::Bluetooth, "bluetooth", "control-center.tabs.bluetooth", "bluetooth"},
      {TabId::Weather, "weather", "control-center.tabs.weather", "weather-cloud-sun"},
      {TabId::Calendar, "calendar", "control-center.tabs.calendar", "calendar-event"},
      {TabId::Notifications, "notifications", "control-center.tabs.notifications", "bell"},
      {TabId::ScreenTime, "screen-time", "control-center.tabs.screen-time", "hourglass"},
  }};

  LayoutSize viewSize(TabId tab) const;
  void navigateHistory(int direction);
  void loadTab(TabId tab);
  void createContent();
  void finishTransition();
  void selectAdjacentVisibleTab(int direction);
  void cycleVisibleTabs(int direction);
  void wireSidebarScroll(InputArea* area);
  void scrollFocusedInputIntoView(InputArea* area) override;
  void scrollSidebarNodeIntoView(const Node* node);
  void scheduleMprisRefreshFor(TabId tab);
  void layoutFullSidebarWidth(Renderer& renderer);
  int visibleTabOrdinal(TabId tab) const;
  void syncTabVisibility();
  bool isTabFeatureAvailable(TabId tab) const;
  bool isTabVisible(TabId tab) const;
  bool isTabShown(TabId tab) const;
  static std::string_view tabKey(TabId tab);
  TabId firstVisibleTab() const;
  TabId tabFromContext(std::string_view context) const;
  bool isDirectSectionOpenContext(std::string_view context) const;
  ControlCenterSidebarMode sidebarModeForOpen(std::string_view context) const;
  static std::size_t tabIndex(TabId id);

  // Controllers can receive service callbacks even when their widgets are unloaded.
  std::array<std::unique_ptr<Tab>, kTabCount> m_tabs;

  // Panel UI structure (rebuilt each create(), nulled in onClose())
  Flex* m_rootLayout = nullptr;
  Flex* m_sidebar = nullptr;
  ScrollView* m_sidebarScrollView = nullptr;
  ScrollViewState m_sidebarScrollState{};
  RovingListNavHost* m_sidebarNav = nullptr;
  InputArea* m_sidebarScrollArea = nullptr;
  Flex* m_content = nullptr;
  InputArea* m_contentDismissArea = nullptr;
  Flex* m_tabBodies = nullptr;
  std::array<Button*, kTabCount> m_tabButtons{};
  Flex* m_body = nullptr;
  Flex* m_outgoing = nullptr;
  TabId m_previousTab = TabId::Home;
  std::vector<TabId> m_history{TabId::Home};
  std::size_t m_historyIndex = 0;
  TabId m_requestedTab = TabId::Home;
  TabId m_activeTab = TabId::Home;
  bool m_activeTabForced = false;
  ConfigService* m_config = nullptr;
  MprisService* m_mpris = nullptr;
  NotificationManager* m_notificationManager = nullptr;
  DependencyService* m_dependencies = nullptr;
  bool m_compact = false;
  bool m_showSidebar = true;
  bool m_hasPowerServices = false;
  bool m_mprisRefreshScheduled = false;
  std::chrono::steady_clock::time_point m_lastMprisRefreshAt;
};
