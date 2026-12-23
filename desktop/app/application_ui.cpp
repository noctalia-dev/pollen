#include "app/main_loop.h"
#include "application.h"
#include "application_internal.h"
#include "config/config_types.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "dbus/accounts/accounts_service.h"
#include "dbus/idle/screensaver_service.h"
#include "dbus/logind/logind_service.h"
#include "dbus/notification/notification_service.h"
#include "i18n/i18n.h"
#include "i18n/i18n_service.h"
#include "icons/icon_resolver.h"
#include "launcher/app_provider.h"
#include "launcher/emoji_provider.h"
#include "launcher/list_provider.h"
#include "launcher/math_provider.h"
#include "launcher/panel_provider.h"
#include "launcher/plugin_launcher_provider.h"
#include "launcher/session_provider.h"
#include "launcher/wallpaper_provider.h"
#include "launcher/window_provider.h"
#include "notification/notifications.h"
#include "pipewire/pipewire_service.h"
#include "pipewire/pipewire_spectrum.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/network.h"
#include "render/backend/render_backend.h"
#include "render/text/font_family.h"
#include "render/text/font_weight_catalog.h"
#include "scripting/plugin_ipc.h"
#include "scripting/plugin_runtime_context.h"
#include "shell/clipboard/clipboard_panel.h"
#include "shell/clipboard/clipboard_paste.h"
#include "shell/control_center/control_center_panel.h"
#include "shell/dialog_popup_settings.h"
#include "shell/dialogs/color_picker_dialog.h"
#include "shell/dialogs/glyph_picker_dialog.h"
#include "shell/launcher/launcher_panel.h"
#include "shell/panel/plugin_panel.h"
#include "shell/session/session_ipc.h"
#include "shell/session/session_panel.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/tray/tray_drawer_panel.h"
#include "shell/wallpaper/panel/wallpaper_panel.h"
#include "shell/wallpaper/wallpaper_paths.h"
#include "shell/wayland/foreign_toplevels.h"
#include "shell/wayland/shell_globals.h"
#include "system/brightness/brightness_service.h"
#include "system/easyeffects_service.h"
#include "system/process/process.h"
#include "ui/app_icon_colorization.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/style.h"
#include "umbriel/umbriel_runtime.h"
#include "util/string_utils.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

namespace {
  constexpr Logger kLog("app");

  bool overviewCloseOnLaunchEnabled(const ConfigService& configService) {
    return configService.config().shell.umbrielOverviewCloseOnLaunchEnabled;
  }
} // namespace

void Application::initUi() {
  initUiRenderSurfacesAndSettings();
  initLockScreenAndSession();
  initInputDispatch();
  initPanelManagerAndPanels();
  initNotificationAndOsd();
  initBarAndLayout();
  initWidgetControllersAndCallbacks();
  // Wiring is complete and outputs are enumerated; build every per-output layer
  // surface once in canonical order. initialize() above only wired dependencies.
  reconcileOutputSurfaces();
}

void Application::initUiRenderSurfacesAndSettings() {

  m_renderContext.initialize(m_glShared);
  m_renderContext.setAsyncTextureCache(&m_asyncTextureCache);
  m_glShared.setGraphicsResetCallback([this](RenderGraphicsResetStatus status) { onGraphicsReset(status); });
  if (!m_glShared.hasSharedContext()) {
    m_asyncTextureCache.setMakeCurrentCallback([this] { m_renderContext.backend().makeCurrentNoSurface(); });
  }
  syncShellFont();
  Style::setRtl(i18n::Service::instance().rtl());
  m_renderContext.setTextBaseDirection(i18n::Service::instance().rtl());
  m_wallpaper.initialize(m_wayland, &m_configService, &m_renderContext, &m_sharedTextureCache, &m_themeService);
  m_screenFrame.initialize(m_wayland, &m_configService, &m_renderContext);
  m_configService.addReloadCallback([this] { m_screenFrame.onConfigReload(); }, "screen-frame");
}

bool Application::syncShellFont() {
  std::string family = text::resolveFontFamily(m_configService.config().shell.font.family);
  const float scale = static_cast<float>(m_configService.config().shell.font.size) / Style::fontSizeBody;
  if (family == m_appliedFontFamily && scale == m_appliedTextScale) {
    return false;
  }
  kLog.info("shell font: family='{}' text scale {:.2f}", family, scale);
  m_renderContext.setTextFontFamily(family);
  m_renderContext.setTextScale(scale);
  m_appliedFontFamily = std::move(family);
  m_appliedTextScale = scale;
  return true;
}

void Application::refreshFontConsumers() {
  text::invalidateFontWeightCatalogCache();
  m_bar.reload();
  m_desktopWidgetsController.requestLayout();
  m_panelManager.requestLayout();
  m_notificationToast.requestLayout();
  m_osdOverlay.requestLayout();
  m_trayMenu.onFontChanged();
  m_colorPickerDialogPopup.requestLayout();
  m_glyphPickerDialogPopup.requestLayout();
  m_searchPickerDialogPopup.requestLayout();
}

void Application::initLockScreenAndSession() {
  m_wallpaper.setAutomationGate([this] {
    return !m_configService.config().wallpaper.automation.pauseOnFullscreen
        || !m_compositorPlatform.foreignToplevels().hasFullscreenToplevel();
  });

  SessionActionHooks sessionActionHooks;
  sessionActionHooks.onLock = [this] {
    return m_compositorPlatform.umbrielRuntime().requestCommand("lock").has_value();
  };
  sessionActionHooks.onLogout = [this] { return m_hookManager.fireBlocking(HookKind::LoggingOut); };
  sessionActionHooks.onReboot = [this] { return m_hookManager.fireBlocking(HookKind::Rebooting); };
  sessionActionHooks.onShutdown = [this] { return m_hookManager.fireBlocking(HookKind::ShuttingDown); };
  sessionActionHooks.onBeforePlainSuspend = [this] { m_skipLockOnNextSleep = true; };
  sessionActionHooks.onPlainSuspendAborted = [this] { m_skipLockOnNextSleep = false; };
  m_sessionActionRunner.setHooks(std::move(sessionActionHooks));
  m_sessionActionRunner.setPowerConfig(m_configService.config().shell.session.power);
  m_configService.addReloadCallback(
      [this] { m_sessionActionRunner.setPowerConfig(m_configService.config().shell.session.power); }, "session-power"
  );
}

void Application::initInputDispatch() {
  m_wayland.setPointerEventCallback([this](const PointerEvent& event) {
    if (m_colorPickerDialogPopup.onPointerEvent(event)) {
      return;
    }
    if (m_glyphPickerDialogPopup.onPointerEvent(event)) {
      return;
    }
    if (m_searchPickerDialogPopup.onPointerEvent(event)) {
      return;
    }
    // Region overlay is layer Overlay + exclusive keyboard; prefer it over the
    // widgets editors (Bottom / OnDemand) so confirm/cancel still work mid-edit.
    if (m_screenshotService.onPointerEvent(event)) {
      return;
    }
    if (m_pluginLayerHost.onPointerEvent(event)) {
      return;
    }
    if (m_desktopWidgetsController.onPointerEvent(event)) {
      return;
    }
    if (m_wallpaper.onPointerEvent(event)) {
      return;
    }
    if (m_trayMenu.onPointerEvent(event)) {
      return;
    }
    if (m_bar.onPointerEvent(event)) {
      return;
    }
    if (m_panelManager.onPointerEvent(event)) {
      return;
    }
    if (m_screenFrame.onPointerEvent(event)) {
      return;
    }
    m_notificationToast.onPointerEvent(event);
  });

  m_wayland.setKeyboardModifiersCallback([this](std::uint32_t modifiers) {
    m_desktopWidgetsController.onKeyboardModifiers(modifiers);
  });
  m_wayland.setKeyboardEventCallback([this](const KeyboardEvent& event) {
    // Grab popups are modal: while one is open it owns the keyboard and ESC
    // dismisses it before anything behind can react.
    if (ContextMenuPopup::dispatchKeyboardEvent(event)) {
      return;
    }
    if (m_trayMenu.onKeyboardEvent(event)) {
      return;
    }
    if (m_colorPickerDialogPopup.isOpen()) {
      m_colorPickerDialogPopup.onKeyboardEvent(event);
      return;
    }
    if (m_glyphPickerDialogPopup.isOpen()) {
      m_glyphPickerDialogPopup.onKeyboardEvent(event);
      return;
    }
    if (m_searchPickerDialogPopup.isOpen()) {
      m_searchPickerDialogPopup.onKeyboardEvent(event);
      return;
    }
    if (m_screenshotService.onKeyboardEvent(event)) {
      return;
    }
    if (m_desktopWidgetsController.onKeyboardEvent(event)) {
      return;
    }
    if (m_pluginLayerHost.onKeyboardEvent(event)) {
      return;
    }
    if (m_notificationToast.onKeyboardEvent(event)) {
      return;
    }
    m_panelManager.onKeyboardEvent(event);
  });
  m_wayland.setKeyboardFocusCallback([this](wl_surface* surface, bool entered) {
    if (!entered) {
      m_panelManager.onKeyboardFocusLost(surface);
    }
  });
}

void Application::initPanelManagerAndPanels() {
  // Panel manager must be before bar so widgets can access PanelManager::instance()
  m_panelManager.initialize(m_compositorPlatform, &m_configService, &m_renderContext);
  if (m_accountsService) {
    m_accountsService->setChangeCallback([this] {
      const auto& file = m_accountsService->iconFile();
      if (!file.empty()) {
        m_asyncTextureCache.invalidatePath(file);
      }
      m_panelManager.refresh();
    });
  }
  m_panelManager.setCloseDesktopWidgetsEditorCallback([this] {
    if (m_desktopWidgetsController.isEditing()) {
      m_desktopWidgetsController.exitEdit();
    }
  });
  // The token lets an already open settings window take focus.
  const auto openSettings = [this](std::string_view page) {
    m_settingsLauncher.open(
        page, m_compositorPlatform.requestActivationToken(m_compositorPlatform.lastPointerSurface())
    );
  };
  m_panelManager.setOpenSettingsWindowCallback(openSettings);
  m_panelManager.setCloseSettingsWindowCallback([this] { m_settingsLauncher.close(); });
  m_panelManager.setToggleSettingsWindowCallback([this, openSettings](const std::string& context) {
    if (m_settingsLauncher.isRunning()) {
      m_settingsLauncher.close();
    } else {
      openSettings(context);
    }
  });
  m_panelManager.setOpenWidgetSettingsCallback([openSettings](const std::string&, const std::string&) {
    openSettings("bars");
  });
  m_panelManager.setOpenPluginSettingsCallback([openSettings](const std::string&) {
    openSettings("plugins");
    return true;
  });
  m_calendarService.setCredentialChangeCallback([this] { retrySecretServiceConsumers(); });
  auto clipboardPanel = std::make_unique<ClipboardPanel>(&m_clipboardService, &m_configService, &m_asyncTextureCache);
  clipboardPanel->setActivateCallback([this](const ClipboardEntry& entry) {
    const ClipboardAutoPasteMode mode = m_configService.config().shell.clipboardAutoPaste;
    if (mode == ClipboardAutoPasteMode::Off) {
      m_panelManager.close();
      return;
    }
    // Auto-paste injects a keystroke into whatever holds keyboard focus. The animated close keeps
    // the panel surface (and its keyboard focus) alive for the duration of the reveal animation, so
    // the keys would land on the closing panel instead of the target window. Close without animation
    // so focus returns to the toplevel before we paste, mirroring the launcher's app-launch close.
    m_panelManager.closePanel(false);
    const bool isImage = entry.isImage();
    m_clipboardAutoPasteTimer.stop();
    m_clipboardAutoPasteTimer.start(std::chrono::milliseconds(Style::animFast + 30), [this, isImage] {
      DeferredCall::callLater([this, isImage] {
        const ClipboardAutoPasteMode activeMode = m_configService.config().shell.clipboardAutoPaste;
        (void)clipboard_paste::pasteEntry(isImage, activeMode, m_virtualKeyboardService);
      });
    });
  });
  m_panelManager.registerPanel("clipboard", std::move(clipboardPanel));
  syncClipboardService();
  m_panelManager.registerPanel("session", std::make_unique<SessionPanel>(&m_configService, m_sessionActionRunner));
  auto controlCenterPanel = std::make_unique<ControlCenterPanel>(ControlCenterServices{
      .notifications = &m_notificationManager,
      .audio = m_pipewireService.get(),
      .easyEffects = m_easyEffectsService.get(),
      .mpris = m_mprisService.get(),
      .config = &m_configService,
      .httpClient = &m_httpClient,
      .weather = &m_weatherService,
      .spectrum = m_pipewireSpectrum.get(),
      .upower = m_upowerService.get(),
      .powerProfiles = m_powerProfilesService.get(),
      .recorder = &m_recorderService,
      .network = m_networkService.get(),
      .modem = m_modemManagerService.get(),
      .networkSecrets = m_networkSecretAgent.get(),
      .externalIp = &m_externalIpService,
      .bluetooth = m_bluetoothService.get(),
      .bluetoothAgent = m_bluetoothAgent.get(),
      .brightness = m_brightnessService.get(),
      .sysmon = m_systemMonitor.get(),
      .nightLight = &m_gammaService,
      .theme = &m_themeService,
      .idleInhibitor = &m_idleInhibitor,
      .dependencies = &m_dependencyService,
      .platform = &m_compositorPlatform,
      .ipc = &m_ipcService,
      .wallpaper = &m_wallpaper,
      .wallpaperScanner = &m_wallpaperScanner,
      .calendar = &m_calendarService,
      .scriptApi = &m_scriptApi,
      .fileWatcher = &m_fileWatcher,
      .clipboard = &m_clipboardService,
      .accounts = m_accountsService.get(),
      .thumbnails = &m_thumbnailService,
      .session = &m_sessionActionRunner,
  });
  ControlCenterPanel* controlCenterPanelPtr = controlCenterPanel.get();
  m_panelManager.registerPanel(pollen::desktop::ipc::network::panel, std::move(controlCenterPanel));
  {
    auto launcherPanel =
        std::make_unique<LauncherPanel>(&m_configService, m_accountsService.get(), &m_asyncTextureCache);
    launcherPanel->addProvider(std::make_unique<AppProvider>(&m_configService, &m_compositorPlatform));
    launcherPanel->addProvider(std::make_unique<WallpaperProvider>(&m_configService, &m_wayland, &m_themeService));
    launcherPanel->addProvider(std::make_unique<WindowProvider>(&m_compositorPlatform));
    launcherPanel->addProvider(
        std::make_unique<PanelProvider>(&m_panelManager, controlCenterPanelPtr, &m_configService)
    );
    launcherPanel->addProvider(std::make_unique<SessionProvider>(&m_configService, &m_sessionActionRunner));
    launcherPanel->addProvider(std::make_unique<MathProvider>(&m_clipboardService, &m_configService, &m_httpClient));
    launcherPanel->addProvider(std::make_unique<EmojiProvider>(&m_clipboardService));
    launcherPanel->setCopiedActivationCallback([this] {
      const ClipboardAutoPasteMode mode = m_configService.config().shell.launcher.autoPaste;
      if (mode == ClipboardAutoPasteMode::Off) {
        return;
      }
      m_launcherAutoPasteTimer.stop();
      m_launcherAutoPasteTimer.start(std::chrono::milliseconds(Style::animFast + 30), [this] {
        DeferredCall::callLater([this] {
          const ClipboardAutoPasteMode activeMode = m_configService.config().shell.launcher.autoPaste;
          (void)clipboard_paste::pasteEntry(false, activeMode, m_virtualKeyboardService);
        });
      });
    });
    launcherPanel->setOnAppLaunchCallback([this] {
      if (!overviewCloseOnLaunchEnabled(m_configService)) {
        return;
      }
      m_compositorPlatform.closeOverview();
    });
    m_launcherPanel = launcherPanel.get();
    m_panelManager.registerPanel("launcher", std::move(launcherPanel));
  }
  m_configService.addReloadCallback(
      [this] {
        if (m_launcherPanel != nullptr) {
          m_launcherPanel->syncUsageOrderingState();
        }
      },
      "launcher-usage"
  );
  reloadPluginLauncherProviders();
  reloadListProviders();
  reloadPluginPanels();
  reloadPluginLayers();
  m_configService.addReloadCallback([this] { m_pluginLayerHost.onConfigReload(); });
  m_compositorPlatform.setOverviewChangeCallback([this] { m_bar.scheduleSmartAutoHideReevaluation(); });
  m_panelManager.setPanelOpenedCallback([this] {
    if (!m_panelManager.hostBarName().empty()) {
      m_bar.revealAutoHideForAttachedPanel(m_panelManager.attachedPanelOutput(), m_panelManager.hostBarName());
    }
  });
  m_panelManager.setPanelClosedCallback([this] {
    m_bar.rearmTooltipForHoveredWidget();
    m_bar.reevaluateAutoHide();
    // Widgets that stay visible while their panel is open re-evaluate on the next update.
    m_bar.refresh();
  });
  m_panelManager.registerPanel(
      std::string(pollen::desktop::ipc::cmd::wallpaperPanel),
      std::make_unique<WallpaperPanel>(
          &m_wayland, &m_configService, &m_thumbnailService, &m_wallpaperScanner, &m_themeService
      )
  );
  m_panelManager.registerPanel("tray-drawer", std::make_unique<TrayDrawerPanel>(m_trayService.get(), &m_configService));
}

void Application::initNotificationAndOsd() {
  m_notificationToast.initialize(
      m_wayland, m_compositorPlatform, &m_configService, &m_notificationManager, &m_renderContext, &m_httpClient
  );
  m_configService.addReloadCallback([this] { m_notificationToast.onConfigReload(); });
  auto applyNotificationFilterConfig = [this] {
    m_notificationManager.setFilters(m_configService.config().notification.filters);
  };
  auto applyHistoryRetention = [this] {
    m_notificationManager.setHistoryRetentionHours(m_configService.config().notification.historyRetentionHours);
  };
  auto applyDismissedHistory = [this] {
    m_notificationManager.setKeepDismissedInHistory(m_configService.config().notification.keepDismissedInHistory);
  };
  applyDismissedHistory();
  m_configService.addReloadCallback(applyDismissedHistory);
  applyHistoryRetention();
  m_configService.addReloadCallback(applyHistoryRetention);
  applyNotificationFilterConfig();
  m_configService.addReloadCallback(applyNotificationFilterConfig);
  m_configService.setNotificationManager(&m_notificationManager);
  m_notificationManager.setSoundPlayer(m_soundPlayer.get());

  TooltipManager::instance().initialize(m_wayland, &m_configService, &m_renderContext);
  m_osdOverlay.initialize(m_wayland, m_compositorPlatform, &m_configService, &m_renderContext);
  m_configService.addReloadCallback([this] { m_osdOverlay.onConfigReload(); });
  m_scriptApi.setShowOsdHook(
      [this](const std::string& icon, const std::string& value, std::optional<double> progress, bool inactive) {
        m_osdOverlay.show(customOsdContent(icon, value, progress, inactive));
      }
  );
  m_idleGraceOverlay.initialize(m_wayland, &m_renderContext);
  m_pluginIdleWatches.initialize(m_wayland);
  m_wayland.extension<ShellGlobals>().setIdleCapabilitiesReadyCallback([this] {
    m_idleManager.reload(m_configService.config().idle);
    m_pluginIdleWatches.onCapabilitiesReady();
  });
  m_idleManager.initialize(
      m_wayland,
      [this](
          const std::string& behaviorName, std::chrono::milliseconds fadeIn, bool willLockSession,
          std::function<void()> onFadeComplete
      ) {
        (void)behaviorName;
        (void)willLockSession;
        const std::uint64_t generation = ++m_idleGraceOverlayGeneration;
        // Snapshot before the overlay fades in. A lock behavior can join an
        // already-active grace period after this callback has run.
        if (m_configService.isLockScreenEnabled()) {
        }
        DeferredCall::callLater([this, generation, fadeIn, done = std::move(onFadeComplete)] mutable {
          if (generation != m_idleGraceOverlayGeneration) {
            return;
          }
          m_idleGraceOverlay.show(fadeIn, std::move(done));
        });
      },
      [this](bool userCancelled, bool willLockSession) {
        ++m_idleGraceOverlayGeneration;
        // Keep the overlay only when handing off to Pollen Desktop's lock screen (avoids a flash).
        // External lockers never take ownership; deferred hide also races with suspend.
        const bool handoffToLockScreen = !userCancelled && willLockSession && m_configService.isLockScreenEnabled();
        if (!handoffToLockScreen) {
          m_idleGraceOverlay.hide();
        }
      }
  );
  m_idleManager.setActionRunner(
      [this](const IdleBehaviorConfig& /*behavior*/, const IdleActionRequest& action) -> bool {
        return runIdleAction(action);
      }
  );
  m_idleManager.setLiveIdleChangeCallback([] {});
  m_idleManager.reload(m_configService.config().idle);
  try {
    m_screenSaverService = std::make_unique<ScreenSaverService>(m_systemBus.get());
    if (m_screenSaverService->active()) {
      m_screenSaverService->setChangeCallback([this](std::int64_t locks) {
        m_idleManager.setScreenSaverInhibitLocks(locks);
        m_pluginIdleWatches.setScreenSaverInhibited(locks > 0);
      });
      m_idleManager.setScreenSaverInhibitLocks(m_screenSaverService->inhibitLocks());
      m_pluginIdleWatches.setScreenSaverInhibited(m_screenSaverService->inhibitLocks() > 0);
    } else {
      m_screenSaverService.reset();
    }
  } catch (const std::exception& e) {
    kLog.warn("idle inhibit service disabled: {}", e.what());
    m_screenSaverService.reset();
  }
  m_configService.addReloadCallback(
      [this] {
        if (m_configService.lastChange().idle) {
          m_idleManager.reload(m_configService.config().idle);
        }
      },
      "idle"
  );
  m_audioOsd.bindOverlay(m_osdOverlay);
  m_audioOsd.setSoundPlayer(m_soundPlayer.get());
  m_screenshotService.setSoundPlayer(m_soundPlayer.get());
  m_brightnessOsd.bindOverlay(m_osdOverlay);
  if (m_brightnessService != nullptr) {
    m_brightnessOsd.primeFromService(*m_brightnessService);
  }
  m_keyboardBacklightOsd.bindOverlay(m_osdOverlay);
  if constexpr (kLockKeysEnabled) {
    m_lockKeysOsd.bindOverlay(m_osdOverlay);
    m_lockKeysOsd.primeFromService(m_lockKeysService);
  }
  m_keyboardLayoutOsd.bindOverlay(m_osdOverlay);
  m_keyboardLayoutOsd.prime(m_compositorPlatform);
  m_mediaOsd.bindOverlay(m_osdOverlay);
  m_privacyOsd.bindOverlay(m_osdOverlay);
  m_privacyOsd.configure(m_configService.config());
  m_configService.addReloadCallback(
      [this] {
        if (m_configService.lastChange().shell) {
          m_privacyOsd.onConfigReload(m_configService.config(), m_pipewireService.get());
          m_bar.refresh();
        }
      },
      "privacy-filters"
  );
}

void Application::initBarAndLayout() {
  m_trayMenu.initialize(m_wayland, &m_configService, m_trayService.get(), &m_renderContext);
  m_trayMenu.setClosedCallback([this] { m_bar.reevaluateAutoHideAfterPopup(); });

  m_recorderService.setChangeCallback([this] {
    m_bar.refresh();
    m_panelManager.refreshPanel("control-center");
  });
  m_bar.initialize({
      .platform = m_compositorPlatform,
      .config = m_configService,
      .recorder = m_recorderService,
      .notifications = &m_notificationManager,
      .tray = m_trayService.get(),
      .audio = m_pipewireService.get(),
      .easyEffects = m_easyEffectsService.get(),
      .upower = m_upowerService.get(),
      .sysmon = m_systemMonitor.get(),
      .powerProfiles = m_powerProfilesService.get(),
      .network = m_networkService.get(),
      .modem = m_modemManagerService.get(),
      .externalIp = &m_externalIpService,
      .idleInhibitor = &m_idleInhibitor,
      .mpris = m_mprisService.get(),
      .audioSpectrum = m_pipewireSpectrum.get(),
      .httpClient = &m_httpClient,
      .weather = &m_weatherService,
      .renderContext = &m_renderContext,
      .nightLight = &m_gammaService,
      .theme = &m_themeService,
      .bluetooth = m_bluetoothService.get(),
      .brightness = m_brightnessService.get(),
      .lockKeys = kLockKeysEnabled ? &m_lockKeysService : nullptr,
      .clipboard = &m_clipboardService,
      .fileWatcher = &m_fileWatcher,
      .screenshots = &m_screenshotService,
      .scriptApi = &m_scriptApi,
  });
  m_screenFrame.setRightClickCallback([this](wl_output* output, float x, float y) {
    if (!m_bar.rightClickNearest(output, x, y)) {
      m_panelManager.togglePanel(
          pollen::desktop::ipc::network::panel, PanelOpenRequest{.output = output, .context = "home"}
      );
    }
  });
  m_idleInhibitor.setAnchorSurfacesProvider([this] { return m_bar.caffeineAnchorSurfaces(); });
  m_panelManager.setClickShieldExcludeRectsProvider([this](wl_output* output) {
    return m_bar.surfaceRectsForOutput(output);
  });
  m_panelManager.setPanelHostProvider([this](wl_output* output, std::string_view barName) {
    return m_bar.panelHostSurface(output, barName);
  });
  m_panelManager.setBarSlotsProvider([this](wl_output* output) { return m_bar.panelBarSlots(output); });
  m_panelManager.setAttachedPanelStateCallback([this](wl_output* output, std::string_view barName, bool open) {
    m_bar.setAttachedPanelOpen(output, barName, open);
  });
  m_panelManager.setAttachedPanelBarSettledCallback([this](wl_output* output, std::string_view barName) {
    return m_bar.isAttachedPanelBarSettled(output, barName);
  });
  m_bar.setAutoHideSuppressionCallback([this](const BarInstance& instance) {
    if (m_trayMenu.isOpen()) {
      return true;
    }
    return m_panelManager.attachedPanelOutput() == instance.output
        && m_panelManager.hostBarName() == instance.barConfig.name;
  });
  m_configService.addReloadCallback([this] { m_panelManager.onConfigReloaded(); });
  m_configService.addReloadCallback([this] {
    if (m_configService.lastChange().shell) {
      reloadListProviders();
    }
  });
  m_configService.addReloadCallback([this] { m_screenCorners.onConfigReload(); });
  m_layerPopupHosts.registerHost(
      [this](wl_surface* surface) { return m_desktopWidgetsController.popupParentContextForSurface(surface); }, {}, {},
      [this] { return m_desktopWidgetsController.fallbackPopupParentContext(); }
  );
  m_layerPopupHosts.registerHost(
      [this](wl_surface* surface) { return m_panelManager.popupParentContextForSurface(surface); },
      [this](wl_surface* surface) { m_panelManager.beginAttachedPopup(surface); },
      [this](wl_surface* surface) { m_panelManager.endAttachedPopup(surface); },
      [this] { return m_panelManager.fallbackPopupParentContext(); }
  );
  m_layerPopupHosts.registerHost(
      [this](wl_surface* surface) { return m_bar.popupParentContextForSurface(surface); },
      [this](wl_surface* surface) { m_bar.beginAttachedPopup(surface); },
      [this](wl_surface* surface) { m_bar.endAttachedPopup(surface); },
      [this] { return m_bar.preferredPopupParentContext(m_compositorPlatform.preferredInteractiveOutput()); }
  );

  const auto dialogSettings = dialogPopupSettings(m_configService);
  m_colorPickerDialogPopup.initialize(m_wayland, dialogSettings, m_renderContext, m_layerPopupHosts);
  m_glyphPickerDialogPopup.initialize(m_wayland, dialogSettings, m_renderContext, m_layerPopupHosts);
  m_searchPickerDialogPopup.initialize(m_wayland, dialogSettings, m_renderContext, m_layerPopupHosts);
  ColorPickerDialog::setPresenter(&m_colorPickerDialogPopup);
  SearchPickerDialog::setPopup(&m_searchPickerDialogPopup);
}

void Application::initWidgetControllersAndCallbacks() {
  auto shouldRefreshControlCenter = [this] { return m_panelManager.isOpenPanel(pollen::desktop::ipc::network::panel); };

  const DesktopWidgetScriptDeps desktopWidgetScriptDeps{
      .scriptApi = &m_scriptApi,
      .fileWatcher = &m_fileWatcher,
      .clipboard = &m_clipboardService,
      .configService = &m_configService,
  };
  const DesktopWidgetRuntimeServices desktopWidgetRuntime{
      .calendar = &m_calendarService,
      .platform = &m_compositorPlatform,
      .pipewire = m_pipewireService.get(),
      .pipewireSpectrum = m_pipewireSpectrum.get(),
      .weather = &m_weatherService,
      .mpris = m_mprisService.get(),
      .httpClient = &m_httpClient,
      .sysmon = m_systemMonitor.get(),
      .scriptDeps = desktopWidgetScriptDeps,
  };
  const DesktopWidgetServices desktopWidgetServices{
      .wayland = m_wayland,
      .config = &m_configService,
      .renderContext = &m_renderContext,
      .runtime = desktopWidgetRuntime,
      .textureCache = &m_sharedTextureCache,
  };
  m_desktopWidgetsController.initialize({
      .widgets = desktopWidgetServices,
      .lockscreenWidgets = nullptr,
  });
  m_iconThemePollSource.setChangeCallback([this] { onIconThemeChanged(); });

  m_configService.addReloadCallback(
      [this] {
        if (IconResolver::setThemeName(m_configService.config().shell.iconTheme)) {
          onIconThemeChanged();
        }
      },
      "shell-icon-theme"
  );

  m_configService.addReloadCallback(
      [this] {
        if (syncShellFont()) {
          refreshFontConsumers();
        }
      },
      "shell-font-family"
  );

  bool lastRtl = i18n::Service::instance().rtl();
  m_configService.addReloadCallback(
      [this, lastRtl] mutable {
        const bool rtl = i18n::Service::instance().rtl();
        if (rtl == lastRtl) {
          return;
        }

        lastRtl = rtl;
        Style::setRtl(rtl);
        m_renderContext.setTextBaseDirection(rtl);
        m_bar.requestLayout();
        m_desktopWidgetsController.requestLayout();
        m_panelManager.requestLayout();
        m_notificationToast.requestLayout();
        m_osdOverlay.requestLayout();
        m_trayMenu.onFontChanged();
        m_colorPickerDialogPopup.requestLayout();
        m_glyphPickerDialogPopup.requestLayout();
        m_searchPickerDialogPopup.requestLayout();
      },
      "shell-language-direction"
  );

  m_timeService.setTickCallback([this] {
    m_wallpaper.onSecondTick();
    m_bar.onSecondTick();
    m_desktopWidgetsController.onSecondTick();
  });
  m_timeService.setPrecisionProvider([this] { return timePrecisionNeeded(); });
  m_timeService.setDeadlineProvider([this] { return m_wallpaper.nextAutomationDeadline(); });

  if (m_pipewireService != nullptr) {
    m_pipewireService->setChangeCallback([this, shouldRefreshControlCenter] {
      if (m_pipewireSpectrum != nullptr) {
        m_pipewireSpectrum->handleAudioStateChanged();
      }
      m_bar.refresh();
      m_desktopWidgetsController.requestUpdate();
      if (shouldRefreshControlCenter()) {
        m_panelManager.refresh();
      }
      if (m_pipewireService != nullptr) {
        m_audioOsd.onAudioStateChanged(*m_pipewireService);
        m_privacyOsd.onPrivacyStateChanged(*m_pipewireService);
      }
    });
    // The first sync can already have completed while the service was created, before this callback existed.
    m_audioOsd.onAudioStateChanged(*m_pipewireService);
    m_pipewireService->setVolumePreviewCallback([this](bool isInput, std::uint32_t id, float volume, bool muted) {
      if (isInput) {
        m_audioOsd.showInput(id, volume, muted);
      } else {
        m_audioOsd.showOutput(id, volume, muted);
      }
    });
  }
  if (m_easyEffectsService != nullptr) {
    m_easyEffectsService->setChangeCallback([this, shouldRefreshControlCenter] {
      m_bar.refresh();
      if (shouldRefreshControlCenter()) {
        m_panelManager.refresh();
      }
    });
  }

  // reconcileOutputSurfaces() creates corners after bars so they stay above shell chrome.
  m_screenCorners.initialize(m_wayland, &m_configService, &m_renderContext);
}

TimeService::Precision Application::timePrecisionNeeded() const {
  // Each host reports its live widgets, including clocks that show seconds.
  if (m_bar.wantsSecondTicks() || m_desktopWidgetsController.wantsSecondTicks()) {
    return TimeService::Precision::Second;
  }
  // Minute is the idle floor: it settles minute-aligned clocks. Wallpaper
  // automation wakes through its own deadline instead.
  return TimeService::Precision::Minute;
}
