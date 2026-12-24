#pragma once

#include "pollen-desktop-ipc/audio.h"
#include "pollen-desktop-ipc/bluetooth.h"
#include "pollen-desktop-ipc/network.h"
#include "render/animation/animation_manager.h"
#include "shell/control_center/control_center_services.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/audio/audio_tab.h"
#include "shell/control_center/tabs/bluetooth_tab.h"
#include "shell/control_center/tabs/calendar_tab.h"
#include "shell/control_center/tabs/home_tab.h"
#include "shell/control_center/tabs/media_tab.h"
#include "shell/control_center/tabs/monitor_tab.h"
#include "shell/control_center/tabs/network/network_tab.h"
#include "shell/control_center/tabs/notifications/notifications_tab.h"
#include "shell/control_center/tabs/power_tab.h"
#include "shell/control_center/tabs/system_tab.h"
#include "shell/control_center/tabs/weather_tab.h"
#include "shell/panel/panel.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

class BluetoothAgent;
class BluetoothService;
class BrightnessService;
namespace umbriel {
  class DesktopState;
}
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
class NetworkSecretAgent;
class INetworkService;
class GammaService;
class NotificationManager;
class PipeWireService;
class PipeWireSpectrum;
class PowerProfilesService;
class SystemMonitorService;
class CalendarService;
class UPowerService;
class Wallpaper;
class WeatherService;
class ClipboardService;

namespace pollen::desktop::theme {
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

  // Available tabs a launcher row can jump straight to, excluding Home.
  struct LauncherTabEntry {
    std::string_view key;
    std::string_view titleKey;
    std::string_view glyph;
  };
  std::vector<LauncherTabEntry> tabsForLauncher() const;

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
  ViewTransition* viewTransition() noexcept override { return m_transition ? &*m_transition : nullptr; }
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
      {TabId::Audio, pollen::desktop::ipc::audio::tab, "control-center.tabs.audio", "volume"},
      {TabId::Monitor, "monitor", "control-center.tabs.monitor", "device-desktop"},
      {TabId::System, "system", "control-center.tabs.system", "activity-heartbeat"},
      {TabId::Power, "power", "control-center.tabs.power", "battery-charging-2"},
      {TabId::Network, pollen::desktop::ipc::network::page, "control-center.tabs.network", "wifi"},
      {TabId::Bluetooth, pollen::desktop::ipc::bluetooth::page, "control-center.tabs.bluetooth", "bluetooth"},
      {TabId::Weather, "weather", "control-center.tabs.weather", "weather-cloud-sun"},
      {TabId::Calendar, "calendar", "control-center.tabs.calendar", "calendar-event"},
      {TabId::Notifications, "notifications", "control-center.tabs.notifications", "bell"},
  }};

  LayoutSize viewSize(TabId tab) const;
  void navigateHistory(int direction);
  void loadTab(TabId tab);
  void createContent();
  void finishTransition();
  void cycleTabs(int direction);
  void scrollFocusedInputIntoView(InputArea* area) override;
  void scheduleMprisRefreshFor(TabId tab);
  bool isTabFeatureAvailable(TabId tab) const;
  TabId tabFromContext(std::string_view context) const;
  static std::size_t tabIndex(TabId id);

  // Controllers can receive service callbacks even when their widgets are unloaded.
  std::array<std::unique_ptr<Tab>, kTabCount> m_tabs;

  // Panel UI structure (rebuilt each create(), nulled in onClose())
  Flex* m_rootLayout = nullptr;
  Flex* m_content = nullptr;
  InputArea* m_contentDismissArea = nullptr;
  Flex* m_tabBodies = nullptr;
  Flex* m_body = nullptr;
  std::optional<ViewTransition> m_transition;
  TabId m_previousTab = TabId::Home;
  std::vector<TabId> m_history{TabId::Home};
  std::size_t m_historyIndex = 0;
  TabId m_requestedTab = TabId::Home;
  TabId m_activeTab = TabId::Home;
  ConfigService* m_config = nullptr;
  MprisService* m_mpris = nullptr;
  NotificationManager* m_notificationManager = nullptr;
  DependencyService* m_dependencies = nullptr;
  bool m_hasPowerServices = false;
  bool m_mprisRefreshScheduled = false;
  std::chrono::steady_clock::time_point m_lastMprisRefreshAt;
};
