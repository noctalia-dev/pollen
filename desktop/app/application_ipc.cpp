#include "app/main_loop.h"
#include "application.h"
#include "application_internal.h"
#include "cli/schema_msg.h"
#include "config/config_types.h"
#include "config/output_config_resolve.h"
#include "core/log.h"
#include "dbus/bluetooth/bluetooth_ipc.h"
#include "dbus/bluetooth/bluetooth_service.h"
#include "dbus/mpris/mpris_ipc.h"
#include "dbus/mpris/mpris_service.h"
#include "dbus/network/inetwork_service.h"
#include "dbus/notification/notification_service.h"
#include "dbus/power/power_profiles_service.h"
#include "i18n/i18n.h"
#include "ipc/ipc_arg_parse.h"
#include "ipc/server.h"
#include "launcher/app_provider.h"
#include "launcher/emoji_provider.h"
#include "launcher/list_provider.h"
#include "launcher/math_provider.h"
#include "launcher/plugin_launcher_provider.h"
#include "launcher/session_provider.h"
#include "launcher/wallpaper_provider.h"
#include "launcher/window_provider.h"
#include "net/url_open.h"
#include "notification/notifications.h"
#include "pipewire/pipewire_ipc.h"
#include "pipewire/pipewire_service.h"
#include "pipewire/pipewire_spectrum.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/gtk_json.h"
#include "pollen-desktop-ipc/qt_json.h"
#include "pollen-desktop-ipc/widget_link.h"
#include "screenshot/screenshot_ipc.h"
#include "scripting/plugin_id.h"
#include "scripting/plugin_ipc.h"
#include "scripting/plugin_runtime_context.h"
#include "shell/bar/bar_ipc.h"
#include "shell/bar/widget_scope.h"
#include "shell/clipboard/clipboard_panel.h"
#include "shell/control_center/control_center_panel.h"
#include "shell/launcher/launcher_panel.h"
#include "shell/panel/plugin_panel.h"
#include "shell/session/session_ipc.h"
#include "shell/session/session_panel.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/tray/tray_drawer_panel.h"
#include "shell/wallpaper/panel/wallpaper_panel.h"
#include "shell/wallpaper/wallpaper_ipc.h"
#include "system/brightness/brightness_service.h"
#include "system/easyeffects_service.h"
#include "system/keyboard_backlight_service.h"
#include "system/process/process.h"
#include "system/terminal_launch.h"
#include "theme/builtin_palettes.h"
#include "theme/builtin_templates.h"
#include "theme/custom_palettes.h"
#include "umbriel-ipc/client.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <format>
#include <nlohmann/json.hpp>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>

namespace {
  constexpr Logger kLog("app");
} // namespace

void Application::initIpc() {
  m_dmenuIpc.setLauncherPanel(m_launcherPanel);
  m_dmenuIpc.setPanelManager(&m_panelManager);
  m_dmenuIpc.start();

  m_ipcService.bind(pollen::desktop::cli::msg::status, [this](const IpcService::Args&) -> IpcService::Result {
    const bool panelOpen = m_panelManager.isOpen();
    return nlohmann::json{
        {"barVisible", m_bar.isVisible()},
        {"panelOpen", panelOpen},
        {"activePanelId", panelOpen ? nlohmann::json(m_panelManager.activePanelId()) : nlohmann::json(nullptr)},
        {"locked", false},
    };
  });

  m_ipcService.bind(pollen::desktop::cli::msg::logLevelSet, [](const IpcService::Args& args) -> IpcService::Result {
    const auto level = *parseLogLevel(args.positionals[0]);
    setLogLevel(level);
    kLog.info("log level set to {}", logLevelName(level));
    return {};
  });

  m_ipcService.bind(pollen::desktop::cli::msg::logLevelGet, [](const IpcService::Args&) -> IpcService::Result {
    return logLevelName(currentLogLevel());
  });

  auto applyNotificationDnd = [this](bool enabled) {
    if (m_notificationManager.doNotDisturb() == enabled) {
      return;
    }
    m_notificationManager.setDoNotDisturb(enabled);
    m_bar.refresh();
    if (m_panelManager.isOpenPanel("control-center")) {
      m_panelManager.refresh();
    }
    m_osdOverlay.show(dndOsdContent(enabled));
  };

  m_ipcService.bind(
      pollen::desktop::cli::msg::notificationDndSet,
      [applyNotificationDnd](const IpcService::Args& args) -> IpcService::Result {
        const auto value = args.positionals[0];
        applyNotificationDnd(value == "on" || value == "true" || value == "1");
        return {};
      }
  );

  m_ipcService.bind(
      pollen::desktop::cli::msg::notificationDndToggle,
      [this, applyNotificationDnd](const IpcService::Args&) -> IpcService::Result {
        applyNotificationDnd(!m_notificationManager.doNotDisturb());
        return {};
      }
  );

  m_ipcService.bind(
      pollen::desktop::cli::msg::notificationDndGet,
      [this](const IpcService::Args&) -> IpcService::Result { return m_notificationManager.doNotDisturb(); }
  );

  m_ipcService.bind(
      pollen::desktop::cli::msg::notificationClearActive, [this](const IpcService::Args&) -> IpcService::Result {
        std::vector<uint32_t> activeIds;
        activeIds.reserve(m_notificationManager.all().size());
        for (const auto& notification : m_notificationManager.all()) {
          activeIds.push_back(notification.id);
        }
        for (const uint32_t id : activeIds) {
          m_notificationManager.close(id, CloseReason::Dismissed);
        }
        if (m_panelManager.isOpenPanel("control-center")) {
          m_panelManager.refresh();
        }
        return {};
      }
  );

  m_ipcService.bind(
      pollen::desktop::cli::msg::notificationInvokeLatest, [this](const IpcService::Args&) -> IpcService::Result {
        // Mirror the toast left-click behavior for the most recent active notification:
        // invoke its "default" action so the source application raises/focuses its window.
        // all() stores notifications oldest-first (push_back), so iterate in reverse for newest.
        const auto& notifications = m_notificationManager.all();
        for (const auto& notification : std::views::reverse(notifications)) {
          const auto& actions = notification.actions; // pairs: [key, label, ...]; "default" must be first.
          if (actions.size() >= 2 && actions[0] == "default") {
            if (!m_notificationManager.invokeAction(notification.id, "default", true)) {
              return std::unexpected("invokeAction failed");
            }
            if (m_panelManager.isOpenPanel("control-center")) {
              m_panelManager.refresh();
            }
            break;
          }
        }
        return {};
      }
  );

  m_ipcService.bind(
      pollen::desktop::cli::msg::notificationClearHistory, [this](const IpcService::Args&) -> IpcService::Result {
        m_notificationManager.clearHistory();
        if (m_panelManager.isOpenPanel("control-center")) {
          m_panelManager.refresh();
        }
        return {};
      }
  );

  m_ipcService.bind(
      pollen::desktop::cli::msg::notificationShow, [this](const IpcService::Args& args) -> IpcService::Result {
        const auto summary = args.positionals[0];
        if (StringUtils::isBlank(summary)) {
          return std::unexpected("notification-show requires a non-empty summary");
        }

        std::int32_t timeoutMs = kDefaultNotificationTimeout;
        if (args.has("--timeout-ms")) {
          const auto value = args.value("--timeout-ms");
          const auto* end = value.data() + value.size();
          const auto [ptr, ec] = std::from_chars(value.data(), end, timeoutMs);
          if (ec != std::errc{} || ptr != end || timeoutMs < 0) {
            return std::unexpected("--timeout-ms must be an integer between 0 and 2147483647");
          }
        }

        Urgency urgency = Urgency::Normal;
        const auto level = args.value("--urgency");
        if (level == "low") {
          urgency = Urgency::Low;
        } else if (level == "critical") {
          urgency = Urgency::Critical;
        }

        const auto optionalText = [&args](std::string_view flag) -> std::optional<std::string> {
          if (!args.has(flag)) {
            return std::nullopt;
          }
          return std::string(args.value(flag));
        };
        auto icon = optionalText("--icon");
        if (icon && !icon->starts_with("pollen-glyph:") && !icon->contains('/') && !icon->starts_with("file:")) {
          icon->insert(0, "pollen-glyph:");
        }

        m_notificationManager.addInternal(
            std::string(args.valueOr("--app-name", "Pollen")), std::string(summary), args.joinedRemaining, urgency,
            timeoutMs, std::move(icon), std::nullopt, optionalText("--category"), optionalText("--desktop-entry")
        );
        return {};
      }
  );

  m_ipcService.bind(pollen::desktop::cli::msg::clipboardClear, [this](const IpcService::Args&) -> IpcService::Result {
    // Pinned entries survive; with nothing pinned this clears the whole history.
    m_clipboardService.history().clearUnpinned();
    return {};
  });

  m_ipcService.bind(
      pollen::desktop::cli::msg::clipboardCopy, [this](const IpcService::Args& args) -> IpcService::Result {
        if (!m_clipboardService.copyText(std::string(args.positionals[0]))) {
          return std::unexpected("failed to set the clipboard selection");
        }
        return {};
      }
  );

  m_ipcService.bind(pollen::desktop::cli::msg::clipboardGet, [this](const IpcService::Args&) -> IpcService::Result {
    return m_clipboardService.clipboardText().value_or("");
  });

  m_ipcService.bind(pollen::desktop::cli::msg::dpmsOn, [this](const IpcService::Args&) -> IpcService::Result {
    if (!m_desktopState.setOutputPower(true)) {
      return std::unexpected("failed to execute dpms-on command");
    }
    return {};
  });

  m_ipcService.bind(pollen::desktop::cli::msg::dpmsOff, [this](const IpcService::Args&) -> IpcService::Result {
    if (!m_desktopState.setOutputPower(false)) {
      return std::unexpected("failed to execute dpms-off command");
    }
    return {};
  });

  m_ipcService.bind(
      pollen::desktop::cli::msg::workspaceSwitch, [this](const IpcService::Args& args) -> IpcService::Result {
        // A bar widget gesture targets its own monitor; a keybind targets the focused one.
        wl_output* output = nullptr;
        if (const auto& context = m_ipcService.invocationContext(); context.has_value()) {
          output = context->output;
        }
        if (output == nullptr) {
          output = m_desktopState.preferredInteractiveOutput();
        }
        const auto& workspaces = m_desktopState.workspaces(output);
        if (workspaces.empty()) {
          return std::unexpected("no workspaces on the target monitor");
        }

        const bool forward = args.positionals[0] == "next";
        const auto active = std::ranges::find(workspaces, true, &Workspace::active);
        std::size_t target = 0;
        if (active == workspaces.end()) {
          target = forward ? 0 : workspaces.size() - 1;
        } else {
          const auto current = static_cast<std::size_t>(std::ranges::distance(workspaces.begin(), active));
          if (forward) {
            if (current + 1 >= workspaces.size()) {
              return {};
            }
            target = current + 1;
          } else {
            if (current == 0) {
              return {};
            }
            target = current - 1;
          }
        }
        if (!m_desktopState.activateWorkspace(output, workspaces[target])) {
          return std::unexpected("workspace activation failed");
        }
        return {};
      }
  );

  m_ipcService.bindCycle(
      pollen::desktop::cli::msg::keyboardLayoutCycle, [this](const IpcService::Args&) -> IpcService::Result {
        if (!m_desktopState.cycleKeyboardLayout()) {
          return std::unexpected("failed to cycle the keyboard layout");
        }
        return {};
      }
  );

  registerSessionIpc(m_ipcService, m_sessionActionRunner, m_configService);

  if (m_powerProfilesService != nullptr) {
    m_powerProfilesService->registerIpc(m_ipcService, [this](std::string_view profile) {
      m_osdOverlay.show(powerProfileOsdContent(profile));
    });
  }
  if (m_networkService != nullptr) {
    m_networkService->registerIpc(m_ipcService, [this](bool enabled) { m_osdOverlay.show(wifiOsdContent(enabled)); });
  }
  if (m_bluetoothService != nullptr) {
    bluetooth::registerIpc(*m_bluetoothService, m_ipcService, [this](bool enabled) {
      m_osdOverlay.show(bluetoothOsdContent(enabled));
    });
  }

  m_osdOverlay.registerIpc(m_ipcService);

  if (m_brightnessService != nullptr) {
    m_brightnessService->registerIpc(m_ipcService, m_desktopState, [this](BrightnessService::BatchChangePhase phase) {
      if (phase == BrightnessService::BatchChangePhase::Begin) {
        m_brightnessOsd.beginBatch();
      } else {
        m_brightnessOsd.endBatch();
      }
    });
  }
  if (m_keyboardBacklightService != nullptr) {
    m_keyboardBacklightService->registerIpc(m_ipcService);
  }
  m_ipcService.bind(
      pollen::desktop::cli::msg::keyboardBacklightOsd, [this](const IpcService::Args& args) -> IpcService::Result {
        const auto value = pollen::desktop::ipc::parseNormalizedOrPercent(args.positionals[0]);
        if (!value.has_value()) {
          return std::unexpected(
              "invalid keyboard backlight value (use percent like 65 or 65%, or normalized like 0.65)"
          );
        }
        m_keyboardBacklightOsd.showValue(*value);
        return {};
      }
  );
  m_ipcService.bind(
      pollen::desktop::cli::msg::brightnessOsd, [this](const IpcService::Args& args) -> IpcService::Result {
        const auto value = pollen::desktop::ipc::parseNormalizedOrPercent(args.positionals[0]);
        if (!value.has_value()) {
          return std::unexpected("invalid brightness value (use percent like 65 or 65%, or normalized like 0.65)");
        }
        m_brightnessOsd.showValue(*value);
        return {};
      }
  );
  m_ipcService.bind(pollen::desktop::cli::msg::volumeOsd, [this](const IpcService::Args& args) -> IpcService::Result {
    if (m_pipewireService == nullptr) {
      return std::unexpected("audio unavailable");
    }
    const auto* sink = m_pipewireService->defaultSink();
    if (sink == nullptr) {
      return std::unexpected("no default output");
    }
    float volume = sink->volume;
    if (!args.positionals.empty()) {
      const auto value = pollen::desktop::ipc::parseNormalizedOrPercent(
          args.positionals[0], maxAudioVolume(m_configService.config().audio) * 100.0F
      );
      if (!value.has_value()) {
        return std::unexpected("invalid volume value (use percent like 65 or 65%, or normalized like 0.65)");
      }
      volume = *value;
    }
    m_audioOsd.showOutputValue(volume, sink->muted);
    return {};
  });
  m_ipcService.bind(
      pollen::desktop::cli::msg::micVolumeOsd, [this](const IpcService::Args& args) -> IpcService::Result {
        if (m_pipewireService == nullptr) {
          return std::unexpected("audio unavailable");
        }
        const auto* source = m_pipewireService->defaultSource();
        if (source == nullptr) {
          return std::unexpected("no default input");
        }
        float volume = source->volume;
        if (!args.positionals.empty()) {
          const auto value = pollen::desktop::ipc::parseNormalizedOrPercent(
              args.positionals[0], maxAudioVolume(m_configService.config().audio) * 100.0F
          );
          if (!value.has_value()) {
            return std::unexpected("invalid mic volume value (use percent like 65 or 65%, or normalized like 0.65)");
          }
          volume = *value;
        }
        m_audioOsd.showInputValue(volume, source->muted);
        return {};
      }
  );
  m_configService.registerIpc(m_ipcService, m_upowerService.get());
  m_ipcService.bind(
      pollen::desktop::cli::msg::pluginDispatch, [this](const IpcService::Args& args) -> IpcService::Result {
        const auto& parts = args.positionals;
        return scripting::PluginIpcRouter::instance().dispatch(
            m_wayland.outputs(), m_desktopState.preferredInteractiveOutputInfo(), parts[0], parts[1], parts[2],
            parts.size() == 4 ? parts[3] : std::string_view{}
        );
      }
  );
  m_ipcService.bind(pollen::desktop::cli::msg::pluginList, [this](const IpcService::Args&) -> IpcService::Result {
    auto plugins = nlohmann::json::array();
    // IPC runs on the main loop, so do not clone or lazy-fetch catalog entries.
    for (const auto& s : m_pluginManager.list(scripting::CatalogAccess::LocalOnly)) {
      plugins.push_back({
          {"id", s.id},
          {"source", s.source},
          {"version", s.version},
          {"enabled", s.enabled},
          {"compatible", s.compatible},
          {"deprecated", s.deprecated},
          {"heldBack", s.heldBack},
          {"latestVersion", s.latestVersion},
          {"latestPluginApiVersion", s.latestPluginApiVersion},
          {"dependencies", s.dependencies},
      });
    }
    return plugins;
  });
  m_ipcService.bind(
      pollen::desktop::cli::msg::pluginEnable, [this](const IpcService::Args& args) -> IpcService::Result {
        auto res = m_pluginManager.enable(args.positionals[0]);
        if (!res.ok) {
          return std::unexpected(std::move(res.error));
        }
        return {};
      }
  );
  m_ipcService.bind(
      pollen::desktop::cli::msg::pluginDisable, [this](const IpcService::Args& args) -> IpcService::Result {
        m_pluginManager.disable(args.positionals[0]);
        return {};
      }
  );
  m_ipcService.bind(pollen::desktop::cli::msg::pluginSourceList, [this](const IpcService::Args&) -> IpcService::Result {
    auto sources = nlohmann::json::array();
    for (const auto& s : m_configService.config().plugins.sources) {
      sources.push_back({{"name", s.name}, {"kind", enumToKey(kPluginSourceKinds, s.kind)}, {"location", s.location}});
    }
    return sources;
  });
  constexpr std::string_view kInvalidSourceName =
      "source name must use letters, digits, '.', '_' or '-', starting with a letter or digit";
  m_ipcService.bind(
      pollen::desktop::cli::msg::pluginSourceAdd,
      [this, kInvalidSourceName](const IpcService::Args& args) -> IpcService::Result {
        const auto& parts = args.positionals;
        if (!isValidPluginSourceName(parts[0])) {
          return std::unexpected(std::string(kInvalidSourceName));
        }
        if (StringUtils::isBlank(parts[2])) {
          return std::unexpected("plugin source location must not be empty");
        }
        m_pluginManager.addSource({
            .kind = *enumFromKey(kPluginSourceKinds, parts[1]),
            .name = std::string(parts[0]),
            .location = std::string(parts[2]),
        });
        return {};
      }
  );
  m_ipcService.bind(
      pollen::desktop::cli::msg::pluginSourceRemove,
      [this, kInvalidSourceName](const IpcService::Args& args) -> IpcService::Result {
        const auto name = args.positionals[0];
        if (!isValidPluginSourceName(name)) {
          return std::unexpected(std::string(kInvalidSourceName));
        }
        if (isDefaultPluginSourceName(name)) {
          return std::unexpected("built-in plugin sources cannot be removed from IPC");
        }
        m_pluginManager.removeSource(std::string(name));
        return {};
      }
  );
  m_ipcService.bind(
      pollen::desktop::cli::msg::pluginSourceUpdate, [this](const IpcService::Args& args) -> IpcService::Result {
        m_pluginManager.update(std::string(args.positionals[0]));
        return {};
      }
  );
  registerBarIpc(m_ipcService, m_bar, m_configService, m_wayland);
  m_desktopWidgetsController.registerIpc(m_ipcService);
  m_panelManager.registerIpc(m_ipcService);

  m_ipcService.bind(
      pollen::desktop::cli::msg::settingsOpen, [this](const IpcService::Args& args) -> IpcService::Result {
        m_panelManager.openSettingsWindow(args.joinedRemaining);
        return {};
      }
  );
  m_ipcService.bind(
      pollen::desktop::cli::msg::settingsOpenWidget, [this](const IpcService::Args& args) -> IpcService::Result {
        pollen::desktop::ipc::WidgetLink link;
        const WaylandOutput* output = nullptr;
        if (args.positionals.empty()) {
          const auto& context = m_ipcService.invocationContext();
          if (!context.has_value() || context->widgetName.empty()) {
            return std::unexpected(
                "settings-open-widget needs <bar-name> <widget-name> unless invoked from a bar widget"
            );
          }
          link.bar = context->barName;
          link.widget = context->widgetName;
          output = m_wayland.outputs().find(context->output);
        } else if (args.positionals.size() == 2 && !args.positionals[1].empty()) {
          link.bar = args.positionals[0];
          link.widget = args.positionals[1];
        } else {
          return std::unexpected("settings-open-widget takes either no arguments or <bar-name> <widget-name>");
        }
        const auto& bars = m_configService.config().bars;
        const auto bar = std::ranges::find(bars, link.bar, &BarConfig::name);
        if (bar == bars.end()) {
          return std::unexpected(std::format("unknown bar \"{}\"", link.bar));
        }
        if (output) {
          if (const auto* match = pollen::desktop::config::matchingBarOverride(*bar, *output);
              match && pollen::desktop::bar::opensMonitorSettings(*bar, *match, link.widget)) {
            link.monitor = match->match;
          }
        }
        m_panelManager.openSettingsWindow(link.page());
        return {};
      }
  );
  m_ipcService.bind(
      pollen::desktop::cli::msg::settingsOpenPlugin, [this](const IpcService::Args& args) -> IpcService::Result {
        const std::string pluginId(args.positionals.front());
        if (!scripting::isValidPluginId(pluginId)) {
          return std::unexpected(std::format("\"{}\" is not a plugin id (expected author/plugin)", pluginId));
        }
        m_panelManager.openSettingsWindow("plugins");
        return {};
      }
  );
  m_ipcService.bind(pollen::desktop::cli::msg::settingsClose, [this](const IpcService::Args&) -> IpcService::Result {
    m_settingsLauncher.close();
    return {};
  });
  m_ipcService.bind(
      pollen::desktop::cli::msg::settingsToggle, [this](const IpcService::Args& args) -> IpcService::Result {
        if (m_settingsLauncher.isRunning()) {
          m_panelManager.closePanel();
          m_settingsLauncher.close();
        } else {
          m_panelManager.openSettingsWindow(args.joinedRemaining);
        }
        return {};
      }
  );

  m_idleInhibitor.registerIpc(m_ipcService);
  m_gammaService.registerIpc(m_ipcService);
  m_themeService.registerIpc(m_ipcService);
  m_templateApplyService.registerIpc(m_ipcService);
  wallpaper::registerIpc(m_ipcService, m_configService, m_wayland, m_wallpaper);
  m_calendarAccounts.registerIpc(m_ipcService);

  namespace ipc = pollen::desktop::ipc;
  m_ipcService.bindRequest(ipc::cmd::dismissWelcome, [this](const nlohmann::json&) -> IpcService::Result {
    if (!SettingsLauncher::dismissWelcome(m_configService)) {
      return std::unexpected("could not dismiss first-login setup");
    }
    return {};
  });
  m_ipcService.bindRequest(ipc::cmd::defaultTerminal, [](const nlohmann::json& request) -> IpcService::Result {
    if (auto id = request.find("id"); id != request.end()) {
      if (!id->is_string()) {
        return std::unexpected("expected a terminal desktop entry ID");
      }
      if (auto saved = terminal_launch::setPreferred(id->get_ref<const std::string&>()); !saved) {
        return std::unexpected(saved.error());
      }
    }
    return terminal_launch::preferred();
  });
  m_ipcService.bindRequest(ipc::cmd::syncPointer, [this](const nlohmann::json& request) -> IpcService::Result {
    ipc::gtk::PointerChanges changes;
    try {
      request.get_to(changes);
    } catch (const nlohmann::json::exception&) {
      return std::unexpected("Expected the changed pointer fields");
    }
    namespace compositor = pollen::umbriel::ipc;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
    const auto layers = compositor::configDump(compositor::socketPath(), deadline);
    if (!layers) {
      return std::unexpected(layers.error());
    }
    m_templateApplyService.refreshAppearance();
    if (layers->at("overrides_path").is_null()
        || !m_appThemeSync.gtkThemes().applyPointer(layers->at("overrides"), changes)) {
      return std::unexpected("Unable to synchronize the pointer preferences");
    }
    return nlohmann::json(nullptr);
  });
  m_ipcService.bindRequest(ipc::cmd::gtkThemes, [this](const nlohmann::json&) -> IpcService::Result {
    return nlohmann::json(m_appThemeSync.gtkThemes().catalog());
  });
  m_ipcService.bindRequest(ipc::cmd::qtColorSchemes, [this](const nlohmann::json&) -> IpcService::Result {
    return nlohmann::json(m_appThemeSync.qtColorScheme().catalog());
  });
  m_ipcService.bindRequest(ipc::cmd::palettes, [](const nlohmann::json&) -> IpcService::Result {
    nlohmann::json out = nlohmann::json::array();
    for (const auto& entry : pollen::desktop::theme::builtinPalettes()) {
      out.push_back({{"id", entry.name}, {"name", entry.name}, {"source", "builtin"}});
    }
    for (const auto& entry : pollen::desktop::theme::availableCustomPalettes()) {
      out.push_back({{"id", entry.name}, {"name", entry.name}, {"source", "custom"}});
    }
    return out;
  });
  m_ipcService.bindRequest(ipc::cmd::templates, [](const nlohmann::json&) -> IpcService::Result {
    std::string err;
    const auto entries = pollen::desktop::theme::loadBuiltinTemplateInfo(&err);
    if (!err.empty()) {
      return std::unexpected(err);
    }
    nlohmann::json out = nlohmann::json::array();
    for (const auto& entry : entries) {
      out.push_back({
          {"id", entry.id},
          {"name", entry.name},
          {"category", entry.category},
          {"outputs", entry.outputPaths},
      });
    }
    return out;
  });
  if (auto socket = ipc::socketPath(); !socket.empty()) {
    m_desktopIpcServer = std::make_unique<pollen::desktop::DesktopIpcServer>(std::move(socket), m_ipcService);
    if (auto started = m_desktopIpcServer->start(); started) {
      m_desktopIpcPollSource = std::make_unique<DesktopIpcPollSource>(*m_desktopIpcServer);
      kLog.info("pollen-desktop IPC listening on {}", m_desktopIpcServer->socketPath());
      m_configService.addReloadCallback([this] { m_desktopIpcServer->configChanged(); }, "ipc");
    } else {
      kLog.warn("failed to start pollen-desktop IPC: {}", started.error());
      m_desktopIpcServer.reset();
    }
  }
  if (m_mprisService) {
    mpris::registerIpc(m_ipcService, *m_mprisService);
  }
  if (m_pipewireService) {
    pipewire_ipc::registerIpc(m_ipcService, m_configService, *m_pipewireService, m_easyEffectsService.get());
  }
  if (m_easyEffectsService) {
    m_easyEffectsService->registerIpc(
        m_ipcService, m_configService, [this](AudioEffectsProfileKind kind, std::string_view profile) {
          m_osdOverlay.show(effectsProfileOsdContent(kind, profile));
        }
    );
  }
  m_recorderService.setFeedback(
      [this](RecorderService::Mode mode, const RecorderService::Outcome& outcome, bool copyToClipboard) {
        const bool replay = mode == RecorderService::Mode::Replay;
        if (!outcome) {
          notify::error(
              "Pollen Desktop",
              i18n::tr(replay ? "notifications.internal.replay-failed" : "notifications.internal.recording-failed"),
              outcome.error()
          );
          return;
        }
        if (copyToClipboard) {
          const auto uri = net::fileUri(*outcome);
          if (!uri || !m_clipboardService.copyText(*uri + "\r\n", ClipboardFiles::uriList)) {
            kLog.warn("Saved video could not be copied to the clipboard");
          }
        }
        if (auto* manager = notify::instance()) {
          namespace rec = pollen::desktop::ipc::recording;
          const std::filesystem::path path = *outcome;
          NotificationRequest request{
              .appName = "Pollen Desktop",
              .summary =
                  i18n::tr(replay ? "notifications.internal.replay-saved" : "notifications.internal.recording-saved"),
              .body = path.filename().string(),
              .origin = NotificationOrigin::Internal,
              .icon = std::format("pollen-glyph:{}", replay ? rec::replayIcon : rec::widgetIcon),
          };
          notify::addFileActions(request, path, "player-play");
          manager->addOrReplace(std::move(request));
        }
      }
  );
  m_recorderService.registerIpc(m_ipcService);
  m_screenshotService.bindNativeScreenshots();
  screenshot::ipc::registerIpc(m_ipcService, m_configService, m_screenshotService);
  namespace msg = pollen::desktop::cli::msg;
  for (const auto* command : {&msg::windowSwitcherCycle, &msg::windowSwitcherHold, &msg::windowSwitcherClose}) {
    m_ipcService.bind(*command, [command](const IpcService::Args& args) -> IpcService::Result {
      auto fields = nlohmann::json::object();
      for (auto word : args.positionals) {
        if (word == "reverse") {
          if (fields.contains("reverse")) {
            return std::unexpected("duplicate window-switcher direction");
          }
          fields["reverse"] = true;
        } else {
          if (fields.contains("scope")) {
            return std::unexpected("duplicate window-switcher scope");
          }
          fields["scope"] = word;
        }
      }
      fields["action"] = command->name;
      namespace ipc = pollen::umbriel::ipc;
      if (!ipc::action(
              ipc::socketPath(), std::move(fields), std::chrono::steady_clock::now() + std::chrono::milliseconds(500)
          )) {
        return std::unexpected("Umbriel rejected the window switcher request");
      }
      return {};
    });
  }
  for (const pollen::desktop::cli::Command& command : pollen::desktop::cli::kMsgCmd.subcommands) {
    if (!m_ipcService.hasHandler(command.name)) {
      kLog.debug("IPC schema command '{}' has no registered handler", command.name);
    }
  }
}

bool Application::runShellCommand(const std::string& command, const std::vector<process::EnvOverride>& env) {
  if (!process::runAsync(command, env)) {
    kLog.warn("command failed to launch: {}", command);
    return false;
  }
  return true;
}

bool Application::runShellCommandBlocking(const std::string& command) {
  // Bounded so a hung hook can't block logout, reboot, or shutdown forever.
  const auto result = process::runSync(command, process::RunOptions{.timeout = std::chrono::seconds(30)});
  if (!result) {
    kLog.warn("command failed: {} exit_code={} stderr={}", command, result.exitCode, result.err);
    return false;
  }
  return true;
}

bool Application::runIdleAction(const IdleActionRequest& action) {
  switch (action.kind) {
  case IdleActionKind::None:
    return true;
  case IdleActionKind::Command:
    return runShellCommand(action.command);
  case IdleActionKind::Lock:
    return m_sessionActionRunner.lock();
  case IdleActionKind::ScreenOff:
    return m_desktopState.setOutputPower(false);
  case IdleActionKind::ScreenOn:
    return m_desktopState.setOutputPower(true);
  case IdleActionKind::Suspend:
    // Idle rules have already resolved their own lock_before_suspend, independent of the menu policy.
    return m_sessionLock->request(SessionRequest::SuspendUnlocked);
  case IdleActionKind::LockAndSuspend:
    return m_sessionActionRunner.lockThenSuspendDetached();
  }
  return false;
}
