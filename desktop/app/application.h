#pragma once

#include "app/service_state_events.h"
#include "app/settings_launcher.h"
#include "calendar/account_manager.h"
#include "calendar/calendar_poll_source.h"
#include "calendar/calendar_reminder_monitor.h"
#include "calendar/calendar_reminder_poll_source.h"
#include "calendar/calendar_service.h"
#include "config/config_poll_source.h"
#include "config/config_service.h"
#include "core/deferred_call_poll_source.h"
#include "core/files/file_watcher.h"
#include "core/timer_manager.h"
#include "core/timer_poll_source.h"
#include "dbus/network/external_ip_service.h"
#include "dbus/notification/notification_poll_source.h"
#include "hooks/hook_manager.h"
#include "icons/desktop_entry_poll_source.h"
#include "icons/icon_theme_poll_source.h"
#include "idle/idle_grace_overlay.h"
#include "idle/idle_inhibitor.h"
#include "idle/idle_manager.h"
#include "idle/plugin_idle_watches.h"
#include "ipc/desktop_ipc_poll_source.h"
#include "ipc/ipc_service.h"
#include "ipc/pixel_stream_service.h"
#include "ipc/server.h"
#include "launcher/dmenu_ipc.h"
#include "net/http_client.h"
#include "net/http_client_poll_source.h"
#include "notification/notification_manager.h"
#include "recording/recorder_service.h"
#include "recovery/restart.h"
#include "render/codecs/thumbnail_service.h"
#include "render/core/async_texture_cache.h"
#include "render/core/shared_texture_cache.h"
#include "render/gl_shared_context.h"
#include "render/render_context.h"
#include "screenshot/screenshot_service.h"
#include "scripting/plugin_browser.h"
#include "scripting/plugin_manager.h"
#include "scripting/plugin_recommendations.h"
#include "scripting/plugin_service_host.h"
#include "scripting/script_api_context.h"
#include "scripting/umbriel_subscriptions.h"
#include "security/secret_store.h"
#include "security/storage_key_provider.h"
#include "shell/bar/bar.h"
#include "shell/desktop/desktop_menu.h"
#include "shell/desktop/desktop_widgets_controller.h"
#include "shell/desktop/icons/desktop_icons.h"
#include "shell/dialogs/color_picker_dialog_popup.h"
#include "shell/dialogs/glyph_picker_dialog_popup.h"
#include "shell/dialogs/layer_popup_host.h"
#include "shell/notification/notification_toast.h"
#include "shell/osd/audio_osd.h"
#include "shell/osd/brightness_osd.h"
#include "shell/osd/keyboard_backlight_osd.h"
#include "shell/osd/keyboard_layout_osd.h"
#include "shell/osd/lock_keys_osd.h"
#include "shell/osd/media_osd.h"
#include "shell/osd/osd_overlay.h"
#include "shell/osd/privacy_osd.h"
#include "shell/panel/panel_manager.h"
#include "shell/plugin_layer/plugin_layer_host.h"
#include "shell/screen_corners/screen_corners.h"
#include "shell/screen_frame/screen_frame.h"
#include "shell/session/session_lock_coordinator.h"
#include "shell/tray/tray_menu.h"
#include "shell/wallpaper/panel/wallpaper_scanner.h"
#include "shell/wallpaper/wallpaper.h"
#include "shell/wayland/clipboard_poll_source.h"
#include "shell/wayland/clipboard_service.h"
#include "shell/wayland/virtual_keyboard_service.h"
#include "system/battery_warning_monitor.h"
#include "system/dependency_service.h"
#include "system/gamma_service.h"
#include "system/location_poll_source.h"
#include "system/location_service.h"
#include "system/lock_keys_poll_source.h"
#include "system/lock_keys_service.h"
#include "system/weather_poll_source.h"
#include "system/weather_service.h"
#include "theme/app_theme_sync.h"
#include "theme/login_sync.h"
#include "theme/template_apply_service.h"
#include "theme/theme_service.h"
#include "time/time_poll_source.h"
#include "time/time_service.h"
#include "ui/signal.h"
#include "umbriel/desktop_state.h"
#include "umbriel/event_stream.h"
#include "wayland/key_repeat_poll_source.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace pollen::desktop::recovery {
  class RunDiagnostics;
}

class LauncherPanel;
class AccountsService;
class BluetoothAgent;
class BluetoothService;
class BrightnessPollSource;
class BrightnessService;
class KeyboardBacklightService;
class EasyEffectsService;
class INetworkService;
class IwdSecretAgent;
class LogindService;
class MainLoop;
class ModemManagerService;
class MprisService;
class NetworkSecretAgent;
class NotificationDaemon;
class PipeWirePollSource;
class PipeWireService;
class WirePlumberMixer;
namespace umbriel {
  class EffectAudio;
}
class PipeWireSpectrum;
class PipeWireSpectrumPollSource;
class PowerProfilesService;
class ScreenSaverPollSource;
class ScreenSaverService;
class SecretServiceWatch;
class SessionBus;
class SessionBusPollSource;
class SoundPlayer;
class SystemBus;
class SystemBusPollSource;
class SystemMonitorService;
class TrayService;
class UPowerService;

class Application {
public:
  Application();
  ~Application();

  [[nodiscard]] int
  run(bool supervised, pollen::desktop::recovery::RunDiagnostics& diagnostics,
      const std::function<void()>& startupReadyCallback = {});

  // Public for signal handler
  static std::atomic<bool> s_shutdownRequested;

private:
  void initServices();
  // Sub-phases of initServices(), called in order.
  void initStyleThemeAndWayland();
  void initWaylandCallbacks();
  void initAuxServicesAndHooks();
  void initSystemBusServices();
  void initBrightnessAndPipewire();
  void initEarlySessionBusAndTray();
  void initSessionBusServices();
  void initUi();
  // Sub-phases of initUi(), called in order.
  void initUiRenderSurfacesAndSettings();
  void initLockScreenAndSession();
  void initInputDispatch();
  void initPanelManagerAndPanels();
  void initNotificationAndOsd();
  void initBarAndLayout();
  void initWidgetControllersAndCallbacks();
  // Single source of truth for surface (re)creation order: (re)builds every
  // per-output layer surface bottom-to-top. Called once after initUi() wiring
  // and on every output change so first-run stacking matches hot reload.
  void reconcileOutputSurfaces();
  void initIpc();
  // (Re)register plugin-backed launcher providers from the enabled plugin set.
  void reloadPluginLauncherProviders();
  // (Re)register custom launcher lists ([shell.launcher.lists.*]).
  void reloadListProviders();
  // (Re)register plugin-backed panels from the enabled plugin set.
  void reloadPluginPanels();
  // Re-register plugin-backed [[layer]] entries from the enabled plugin set.
  void reloadPluginLayers();
  // When [plugins].auto_update is on, pull git sources per the configured mode. Run once at
  // startup and on a 6h repeating timer so long-lived sessions pick up new plugin versions.
  void runPluginAutoUpdate();
  void scheduleNotificationShellRefresh();
  void syncClipboardService();
  void syncStorageKeyProvider();
  bool runShellCommand(const std::string& command, const std::vector<process::EnvOverride>& env = {});
  bool runShellCommandBlocking(const std::string& command);
  bool runIdleAction(const IdleActionRequest& action);
  void onIconThemeChanged();
  void refreshIconConsumers();
  // Applies the effective shell font family and size to the renderer; true if either changed.
  bool syncShellAppearance();
  void refreshFontConsumers();
  // Points SVG icons of a theme that follows the color scheme at the current palette; true when that changed
  // what they draw, after reloading the cached textures.
  bool updateIconColorScheme();
  // Finest time boundary the currently visible shell UI needs. Drives the time
  // poll source so it can park between boundaries instead of waking every second.
  TimeService::Precision timePrecisionNeeded() const;
  void onGraphicsReset(RenderGraphicsResetStatus status);
  void recoverGraphicsAfterReset();
  void requestAllSurfacesRedraw();
  std::vector<PollSource*> currentPollSources();
  std::vector<PollSource*> buildPollSources();

  WaylandConnection m_wayland;
  umbriel::DesktopState m_desktopState{m_wayland};
  umbriel::EventStream m_umbrielEvents{m_desktopState};
  scripting::UmbrielSubscriptions m_umbrielSubscriptions;
  security::SecretStore m_secretStore;
  security::StorageKeyProvider m_storageKeyProvider{m_secretStore};
  ClipboardService m_clipboardService{m_storageKeyProvider};
  TextInputService m_textInputService;
  SettingsLauncher m_settingsLauncher;
  VirtualKeyboardService m_virtualKeyboardService;
  ConfigService m_configService;
  HttpClient m_httpClient;
  FileWatcher m_fileWatcher;
  pollen::desktop::theme::ThemeService m_themeService{m_configService, m_httpClient};
  pollen::desktop::theme::TemplateApplyService m_templateApplyService{m_configService, m_httpClient};
  scripting::ScriptApiContext m_scriptApi;
  scripting::PluginManager m_pluginManager{m_configService};
  scripting::PluginBrowser m_pluginBrowser{m_configService, m_pluginManager};
  scripting::PluginRecommendations m_pluginRecommendations{m_configService, m_httpClient, m_pluginManager};
  scripting::PluginServiceHost m_pluginServiceHost{m_scriptApi, &m_httpClient, &m_clipboardService, &m_fileWatcher};
  TimeService m_timeService;
  LockKeysService m_lockKeysService;
  NotificationManager m_notificationManager;
  CalendarService m_calendarService;
  calendar::AccountManager m_calendarAccounts{m_configService, m_calendarService};
  CalendarReminderMonitor m_calendarReminderMonitor{m_configService, m_notificationManager};
  std::unique_ptr<SessionBus> m_bus;
  // Set when the early session bus connection fails. Reported once i18n has been
  // initialized in initStyleThemeAndWayland().
  std::optional<std::string> m_earlySessionBusError;
  std::unique_ptr<SystemBus> m_systemBus;
  std::unique_ptr<LogindService> m_logindService;
  std::unique_ptr<AccountsService> m_accountsService;
  std::unique_ptr<ScreenSaverService> m_screenSaverService;
  std::unique_ptr<ScreenSaverPollSource> m_screenSaverPollSource;
  std::unique_ptr<SystemMonitorService> m_systemMonitor;
  IdleInhibitor m_idleInhibitor;
  IdleManager m_idleManager;
  PluginIdleWatches m_pluginIdleWatches;
  IdleGraceOverlay m_idleGraceOverlay;
  std::uint64_t m_idleGraceOverlayGeneration = 0;
  HookManager m_hookManager;
  DependencyService m_dependencyService;
  GammaService m_gammaService;
  RecorderService m_recorderService{m_configService.config().shell.recording};
  ScreenshotService m_screenshotService{
      m_wayland, m_desktopState, m_configService, m_notificationManager, &m_clipboardService
  };
  std::unique_ptr<MprisService> m_mprisService;
  std::unique_ptr<PowerProfilesService> m_powerProfilesService;
  std::unique_ptr<INetworkService> m_networkService;
  std::unique_ptr<NetworkSecretAgent> m_networkSecretAgent;
  ExternalIpService m_externalIpService{&m_httpClient, &m_configService};
  std::unique_ptr<IwdSecretAgent> m_iwdSecretAgent;
  // Declared before m_bluetoothService so it outlives the raw pointer in that service.
  std::unique_ptr<UPowerService> m_upowerService;
  std::unique_ptr<BluetoothService> m_bluetoothService;
  std::unique_ptr<BluetoothAgent> m_bluetoothAgent;
  std::unique_ptr<ModemManagerService> m_modemManagerService;
  Timer m_bluetoothResumeTimer;
  bool m_notificationShellRefreshScheduled = false;
  ServiceStateEvents m_serviceStateEvents{m_hookManager, m_osdOverlay};
  BatteryWarningMonitor m_batteryWarningMonitor;
  std::unique_ptr<BrightnessService> m_brightnessService;
  std::unique_ptr<KeyboardBacklightService> m_keyboardBacklightService;
  std::unique_ptr<TrayService> m_trayService;
  std::unique_ptr<NotificationDaemon> m_notificationDaemon;
  std::unique_ptr<SecretServiceWatch> m_secretServiceWatch;
  std::unique_ptr<PipeWireService> m_pipewireService;
  std::unique_ptr<WirePlumberMixer> m_wirePlumberMixer;
  std::unique_ptr<EasyEffectsService> m_easyEffectsService;
  std::unique_ptr<PipeWireSpectrum> m_pipewireSpectrum;
  std::unique_ptr<umbriel::EffectAudio> m_effectAudio;
  std::shared_ptr<SoundPlayer> m_soundPlayer;

  GlSharedContext m_glShared;
  SharedTextureCache m_sharedTextureCache;
  RenderContext m_renderContext;
  // Image controls in panels retain cache-backed handles during teardown.
  AsyncTextureCache m_asyncTextureCache;
  // What updateIconColorScheme() last applied.
  std::vector<std::string> m_iconColorSchemeRoots;
  Palette m_iconColorSchemePalette;
  // Outlives the panels, widgets, and layers whose pixel stream views register with it.
  PixelStreamService m_pixelStreamService;
  ThumbnailService m_thumbnailService;
  WallpaperScanner m_wallpaperScanner;
  ScreenFrame m_screenFrame;
  Bar m_bar;
  SessionActionRunner m_sessionActionRunner{m_desktopState};
  std::optional<SessionLockCoordinator> m_sessionLock;
  PanelManager m_panelManager;
  // Owned by m_panelManager; kept raw so plugin launcher providers can be re-applied.
  LauncherPanel* m_launcherPanel = nullptr;
  // Ids of plugin-backed panels currently registered with m_panelManager, so a
  // reload can retire the previous set before registering the new one.
  std::vector<std::string> m_pluginPanelIds;
  PluginLayerHost m_pluginLayerHost{
      PluginLayerServices{
          .platform = m_desktopState,
          .wayland = m_wayland,
          .renderContext = &m_renderContext,
          .config = &m_configService
      },
      m_scriptApi, &m_fileWatcher, &m_httpClient, &m_clipboardService
  };
  NotificationToast m_notificationToast{m_wayland,       m_desktopState, m_configService, m_notificationManager,
                                        m_renderContext, m_httpClient};
  AudioOsd m_audioOsd;
  BrightnessOsd m_brightnessOsd;
  KeyboardBacklightOsd m_keyboardBacklightOsd;
  MediaOsd m_mediaOsd;
  LockKeysOsd m_lockKeysOsd;
  KeyboardLayoutOsd m_keyboardLayoutOsd;
  PrivacyOsd m_privacyOsd;
  OsdOverlay m_osdOverlay;
  ScreenCorners m_screenCorners;
  TrayMenu m_trayMenu;
  Wallpaper m_wallpaper{m_wayland, m_configService, m_renderContext, m_sharedTextureCache, m_themeService};
  DesktopWidgetsController m_desktopWidgetsController;
  DesktopIcons m_desktopIcons{m_wayland, m_renderContext, m_configService, m_bar};
  DesktopMenu m_desktopMenu{
      m_wayland,          m_renderContext, m_configService, m_panelManager, m_desktopWidgetsController,
      m_clipboardService, m_desktopIcons
  };
  LayerPopupHostRegistry m_layerPopupHosts;
  ColorPickerDialogPopup m_colorPickerDialogPopup;
  GlyphPickerDialogPopup m_glyphPickerDialogPopup;

  // Poll sources (must outlive MainLoop)
  std::optional<pollen::desktop::recovery::RestartListener> m_restartListener;
  bool m_restartRequested = false;
  std::unique_ptr<SessionBusPollSource> m_busPollSource;
  std::unique_ptr<SystemBusPollSource> m_systemBusPollSource;
  NotificationPollSource m_notificationPollSource{m_notificationManager};
  DeferredCallPollSource m_deferredCallPollSource;
  TimePollSource m_timePollSource{m_timeService};
  ConfigPollSource m_configPollSource{m_configService};
  DesktopEntryPollSource m_desktopEntryPollSource;
  IconThemePollSource m_iconThemePollSource;
  ClipboardPollSource m_clipboardPollSource{m_clipboardService};
  TimerPollSource m_timerPollSource;
  KeyRepeatPollSource m_keyRepeatPollSource{m_wayland};
  LockKeysPollSource m_lockKeysPollSource{m_lockKeysService};
  std::unique_ptr<BrightnessPollSource> m_brightnessPollSource;
  std::unique_ptr<PipeWirePollSource> m_pipewirePollSource;
  std::unique_ptr<PipeWireSpectrumPollSource> m_pipewireSpectrumPollSource;
  IpcService m_ipcService;
  std::unique_ptr<pollen::desktop::DesktopIpcServer> m_desktopIpcServer;
  std::unique_ptr<DesktopIpcPollSource> m_desktopIpcPollSource;
  DmenuIpcService m_dmenuIpc;
  LocationService m_locationService;
  WeatherService m_weatherService;
  HttpClientPollSource m_httpClientPollSource{m_httpClient};
  FileWatchPollSource m_fileWatchPollSource{m_fileWatcher};
  LocationPollSource m_locationPollSource{m_locationService};
  WeatherPollSource m_weatherPollSource{m_weatherService};
  CalendarPollSource m_calendarPollSource{m_calendarService};
  CalendarReminderPollSource m_calendarReminderPollSource{m_calendarReminderMonitor};
  Timer m_clipboardAutoPasteTimer;
  Timer m_launcherAutoPasteTimer;
  Timer m_pluginAutoUpdateTimer;
  Timer m_graphicsRecoveryTimer;
  pollen::desktop::theme::LoginSync m_loginSync{m_configService, m_themeService, m_wayland};
  pollen::desktop::theme::AppThemeSync m_appThemeSync{
      m_configService, m_themeService, m_templateApplyService, m_hookManager,
      [this] { return m_wallpaper.changeInProgress(); }
  };
  static constexpr int kMaxGraphicsRecoveryAttempts = 8;
  int m_graphicsRecoveryAttempts = 0;
  bool m_graphicsRecoveryScheduled = false;

  std::unique_ptr<MainLoop> m_mainLoop;

  // Kept last so it disconnects before the surfaces it refreshes are destroyed.
  Signal<>::ScopedConnection m_cornerRadiusConn;
};
