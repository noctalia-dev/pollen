#include "shell/control_center/control_registry.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "dbus/bluetooth/bluetooth_service.h"
#include "dbus/mpris/mpris_service.h"
#include "dbus/network/inetwork_service.h"
#include "dbus/network/network_display.h"
#include "dbus/power/power_profiles_service.h"
#include "i18n/i18n.h"
#include "idle/idle_inhibitor.h"
#include "notification/notification_manager.h"
#include "notification/notifications.h"
#include "pipewire/pipewire_service.h"
#include "pollen-desktop-ipc/audio.h"
#include "recording/recorder_indicator.h"
#include "scripting/plugin_manifest.h"
#include "scripting/plugin_registry.h"
#include "shell/control_center/control_center_services.h"
#include "shell/control_center/tab.h"
#include "shell/keyboard_layout_label.h"
#include "shell/panel/panel_manager.h"
#include "shell/wayland/shell_globals.h"
#include "system/gamma_service.h"
#include "system/weather_service.h"
#include "theme/theme_service.h"
#include "time/time_format.h"
#include "umbriel/desktop_state.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <utility>
#include <vector>

std::string ControlTile::status() const {
  if (!isToggle()) {
    return {};
  }
  return i18n::tr(active() ? "common.states.on" : "common.states.off");
}

namespace {
  void openTab(std::string_view tab) {
    PanelManager::instance().togglePanel("control-center", PanelOpenRequest{.context = tab});
  }

  class WifiTile final : public ControlTile {
  public:
    explicit WifiTile(INetworkService* svc) : m_svc(svc) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.wifi"); }
    std::string status() const override {
      if (active()) {
        const NetworkState& state = m_svc->state();
        if (state.kind == NetworkConnectivity::Wireless && state.connected && !state.ssid.empty()) {
          return state.ssid;
        }
      }
      return ControlTile::status();
    }
    static constexpr std::string_view kIconOn = "wifi";
    static constexpr std::string_view kIconOff = "wifi-off";
    std::string_view iconOn() const override { return kIconOn; }
    std::string_view iconOff() const override { return kIconOff; }
    std::string displayIcon() const override {
      if (m_svc == nullptr || !m_svc->available()) {
        return "wifi-question";
      }
      return network_display::wifiGlyphForState(m_svc->state());
    }
    bool enabled() const override { return m_svc != nullptr && m_svc->available(); }
    bool isToggle() const override { return true; }
    bool active() const override { return m_svc != nullptr && m_svc->state().wirelessEnabled; }
    void onClick() override {
      if (m_svc != nullptr) {
        m_svc->setWirelessEnabled(!m_svc->state().wirelessEnabled);
      }
    }
    std::string_view detailTab() const override { return "network"; }

  private:
    INetworkService* m_svc;
  };

  class BluetoothTile final : public ControlTile {
  public:
    explicit BluetoothTile(BluetoothService* svc) : m_svc(svc) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.bluetooth"); }
    std::string status() const override {
      if (active()) {
        auto alias = m_svc->firstConnectedAlias();
        if (!alias.empty()) {
          return alias;
        }
      }
      return ControlTile::status();
    }
    static constexpr std::string_view kIconOn = "bluetooth";
    static constexpr std::string_view kIconOff = "bluetooth-off";
    std::string_view iconOn() const override { return kIconOn; }
    std::string_view iconOff() const override { return kIconOff; }
    bool enabled() const override { return m_svc != nullptr && m_svc->state().adapterPresent; }
    bool isToggle() const override { return true; }
    bool active() const override { return m_svc != nullptr && m_svc->state().powered; }
    void onClick() override {
      if (m_svc != nullptr) {
        m_svc->setPowered(!m_svc->state().powered);
      }
    }
    std::string_view detailTab() const override { return "bluetooth"; }

  private:
    BluetoothService* m_svc;
  };

  class NightlightTile final : public ControlTile {
  public:
    NightlightTile(GammaService* svc, WaylandConnection* wayland) : m_svc(svc), m_wayland(wayland) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.nightlight"); }
    bool enabled() const override {
      return m_svc != nullptr && m_wayland != nullptr && m_wayland->extension<ShellGlobals>().gammaControlManager();
    }
    std::string status() const override {
      if (m_svc == nullptr) {
        return {};
      }
      if (m_svc->forceEnabled()) {
        return i18n::tr("control-center.tiles.nightlight-states.forced");
      }
      if (!m_svc->enabled()) {
        return i18n::tr("common.states.off");
      }
      // Scheduled and currently warming the screen.
      if (m_svc->active()) {
        return i18n::tr("control-center.tiles.nightlight-states.scheduled-night");
      }
      // Scheduled but in the day phase: surface that the click "took" even
      // though the service is in day phase.
      return i18n::tr("control-center.tiles.nightlight-states.scheduled-day");
    }
    std::string_view iconOn() const override {
      return m_svc != nullptr && m_svc->forceEnabled() ? "nightlight-forced" : "nightlight-on";
    }
    static constexpr std::string_view kIconOff = "nightlight-off";
    std::string_view iconOff() const override { return kIconOff; }
    bool isToggle() const override { return true; }
    bool active() const override { return m_svc != nullptr && (m_svc->forceEnabled() || m_svc->active()); }
    void onClick() override {
      if (!enabled() || m_svc == nullptr) {
        return;
      }
      m_svc->toggleEnabled();
    }
    std::function<void()> rightClickAction() override {
      return [this] {
        if (enabled()) {
          m_svc->toggleForceEnabled();
        }
      };
    }

  private:
    GammaService* m_svc;
    WaylandConnection* m_wayland;
  };

  class NotificationTile final : public ControlTile {
  public:
    explicit NotificationTile(NotificationManager* svc) : m_svc(svc) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.notification"); }
    static constexpr std::string_view kIconOn = "bell-off";
    static constexpr std::string_view kIconOff = "bell";
    std::string_view iconOn() const override { return kIconOn; }
    std::string_view iconOff() const override { return kIconOff; }
    bool enabled() const override { return m_svc != nullptr; }
    bool isToggle() const override { return true; }
    bool active() const override { return m_svc != nullptr && m_svc->doNotDisturb(); }
    void onClick() override {
      if (m_svc != nullptr) {
        m_svc->toggleDoNotDisturb();
      }
    }
    std::string_view detailTab() const override { return "notifications"; }

  private:
    NotificationManager* m_svc;
  };

  class DarkModeTile final : public ControlTile {
  public:
    explicit DarkModeTile(pollen::desktop::theme::ThemeService* svc) : m_svc(svc) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.appearance"); }
    std::string status() const override {
      if (m_svc == nullptr) {
        return {};
      }
      switch (m_svc->configuredMode()) {
      case ThemeMode::Dark:
        return i18n::tr("control-center.tiles.dark-mode.dark");
      case ThemeMode::Light:
        return i18n::tr("control-center.tiles.dark-mode.light");
      case ThemeMode::Auto:
        return i18n::tr("control-center.tiles.dark-mode.auto");
      }
      return {};
    }
    static constexpr std::string_view kIcon = "theme-mode";
    std::string_view iconOn() const override { return kIcon; }
    std::string_view iconOff() const override { return kIcon; }
    bool isToggle() const override { return true; }
    bool active() const override { return m_svc != nullptr && m_svc->configuredMode() != ThemeMode::Light; }
    void onClick() override {
      if (m_svc != nullptr) {
        m_svc->cycleMode();
      }
    }

  private:
    pollen::desktop::theme::ThemeService* m_svc;
  };

  class IdleInhibitorTile final : public ControlTile {
  public:
    explicit IdleInhibitorTile(IdleInhibitor* svc) : m_svc(svc) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.caffeine"); }
    static constexpr std::string_view kIconOn = "caffeine-on";
    static constexpr std::string_view kIconOff = "caffeine-off";
    std::string_view iconOn() const override { return kIconOn; }
    std::string_view iconOff() const override { return kIconOff; }
    bool enabled() const override { return m_svc != nullptr && m_svc->available(); }
    bool isToggle() const override { return true; }
    bool active() const override { return m_svc != nullptr && m_svc->enabled(); }
    void onClick() override {
      if (m_svc != nullptr) {
        m_svc->toggle();
      }
    }

  private:
    IdleInhibitor* m_svc;
  };

  std::string audioStatus(const AudioNode* node) {
    if (node == nullptr || !node->available) {
      return i18n::tr("control-center.tiles.unavailable");
    }
    return node->muted ? i18n::tr("control-center.tiles.muted") : std::format("{:.0f}%", node->volume * 100);
  }

  class AudioTile final : public ControlTile {
  public:
    explicit AudioTile(PipeWireService* svc) : m_svc(svc) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.audio"); }
    bool enabled() const override {
      const auto* node = m_svc ? m_svc->defaultSink() : nullptr;
      return node && node->available;
    }
    std::string status() const override { return audioStatus(m_svc ? m_svc->defaultSink() : nullptr); }
    static constexpr std::string_view kIconOn = "volume-x";
    static constexpr std::string_view kIconOff = "volume-high";
    std::string_view iconOn() const override { return kIconOn; }
    std::string_view iconOff() const override { return kIconOff; }
    bool isToggle() const override { return true; }
    bool active() const override {
      if (m_svc == nullptr) {
        return false;
      }
      const AudioNode* sink = m_svc->defaultSink();
      return sink != nullptr && sink->muted;
    }
    void onClick() override {
      if (m_svc != nullptr) {
        if (const AudioNode* sink = m_svc->defaultSink(); sink != nullptr) {
          m_svc->setMuted(!sink->muted);
        }
      }
    }
    std::string_view detailTab() const override { return pollen::desktop::ipc::audio::tab; }

  private:
    PipeWireService* m_svc;
  };

  class MicMuteTile final : public ControlTile {
  public:
    explicit MicMuteTile(PipeWireService* svc) : m_svc(svc) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.mic"); }
    bool enabled() const override {
      const auto* node = m_svc ? m_svc->defaultSource() : nullptr;
      return node && node->available;
    }
    std::string status() const override { return audioStatus(m_svc ? m_svc->defaultSource() : nullptr); }
    static constexpr std::string_view kIconOn = "microphone-mute";
    static constexpr std::string_view kIconOff = "microphone";
    std::string_view iconOn() const override { return kIconOn; }
    std::string_view iconOff() const override { return kIconOff; }
    bool isToggle() const override { return true; }
    bool active() const override {
      if (m_svc == nullptr) {
        return false;
      }
      const AudioNode* source = m_svc->defaultSource();
      return source != nullptr && source->muted;
    }
    void onClick() override {
      if (m_svc != nullptr) {
        if (const AudioNode* source = m_svc->defaultSource(); source != nullptr) {
          m_svc->setMicMuted(!source->muted);
        }
      }
    }
    std::string_view detailTab() const override { return pollen::desktop::ipc::audio::tab; }

  private:
    PipeWireService* m_svc;
  };

  class PowerProfileTile final : public ControlTile {
  public:
    explicit PowerProfileTile(PowerProfilesService* svc) : m_svc(svc) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.power-profile"); }
    bool enabled() const override { return m_svc && (!m_svc->activeProfile().empty() || !m_svc->profiles().empty()); }
    std::string status() const override {
      if (m_svc != nullptr && !m_svc->activeProfile().empty()) {
        return profileLabel(m_svc->activeProfile());
      }
      return {};
    }
    std::string_view iconOn() const override {
      return profileGlyphName(m_svc != nullptr ? m_svc->activeProfile() : "");
    }
    static constexpr std::string_view kIconOff = "balanced";
    std::string_view iconOff() const override { return kIconOff; }
    bool isToggle() const override { return true; }
    bool active() const override {
      return m_svc != nullptr && !m_svc->activeProfile().empty() && m_svc->activeProfile() != "balanced";
    }
    void onClick() override { cycle(1); }
    std::string_view detailTab() const override { return "power"; }
    std::function<void()> rightClickAction() override {
      return [this] { cycle(-1); };
    }
    bool onScroll(int direction) override {
      if (direction == 0) {
        return false;
      }
      cycle(direction);
      return true;
    }

  private:
    void cycle(int direction) {
      if (m_svc != nullptr) {
        (void)m_svc->cycleActiveProfile(direction);
      }
    }

    PowerProfilesService* m_svc;
  };

  class WeatherTile final : public ControlTile {
  public:
    explicit WeatherTile(WeatherService* svc) : m_svc(svc) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.weather"); }
    std::string status() const override {
      if (m_svc != nullptr && m_svc->enabled() && m_svc->hasData()) {
        const auto& snapshot = m_svc->snapshot();
        const int temp = static_cast<int>(std::lround(m_svc->displayTemperature(snapshot.current.temperatureC)));
        return std::format("{}{}", temp, m_svc->displayTemperatureUnit());
      }
      return {};
    }
    std::string displayIcon() const override {
      if (m_svc == nullptr || !m_svc->enabled()) {
        return "weather-cloud-off";
      }
      if (m_svc->hasData()) {
        const auto& snapshot = m_svc->snapshot();
        return std::string(WeatherService::glyphForCode(snapshot.current.weatherCode, snapshot.current.isDay));
      }
      return "weather-cloud";
    }
    static constexpr std::string_view kIcon = "weather-cloud-sun";
    std::string_view iconOn() const override { return kIcon; }
    std::string_view iconOff() const override { return kIcon; }
    void onClick() override { openTab("weather"); }
    std::function<void()> rightClickAction() override {
      return [this] { onClick(); };
    }

  private:
    WeatherService* m_svc;
  };

  class KeyboardLayoutTile final : public ControlTile {
  public:
    KeyboardLayoutTile(umbriel::DesktopState* platform, ConfigService* config)
        : m_platform(platform), m_config(config) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.keyboard"); }
    std::string status() const override {
      const std::string layoutName = resolvedLayoutName();
      if (m_config == nullptr) {
        return formatKeyboardLayoutLabel(layoutName, KeyboardLayoutDisplayMode::Short);
      }
      return resolveKeyboardLayoutLabel(
          layoutName, KeyboardLayoutDisplayMode::Short, m_config->config().shell.keyboardLayout.customLabels
      );
    }
    static constexpr std::string_view kIcon = "keyboard";
    std::string_view iconOn() const override { return kIcon; }
    std::string_view iconOff() const override { return kIcon; }
    void onClick() override {
      if (m_platform != nullptr) {
        m_platform->cycleKeyboardLayout();
      }
      PanelManager::instance().refresh();
    }

  private:
    std::string resolvedLayoutName() const {
      if (m_platform && m_platform->keyboardLayout()) {
        return m_platform->keyboardLayout()->currentName();
      }
      return {};
    }

    umbriel::DesktopState* m_platform = nullptr;
    ConfigService* m_config = nullptr;
  };

  class MediaTile final : public ControlTile {
  public:
    explicit MediaTile(MprisService* svc) : m_svc(svc) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.media"); }
    std::string status() const override {
      const auto player = m_svc ? m_svc->activePlayer() : std::nullopt;
      if (!player) {
        return i18n::tr("control-center.home.media.idle");
      }
      return player->title.empty() ? player->identity : player->title;
    }
    static constexpr std::string_view kIconOn = "media-pause";
    static constexpr std::string_view kIconOff = "media-play";
    std::string_view iconOn() const override { return kIconOn; }
    std::string_view iconOff() const override { return kIconOff; }
    bool isToggle() const override { return true; }
    bool active() const override {
      if (m_svc == nullptr) {
        return false;
      }
      const auto active = m_svc->activePlayer();
      return active.has_value() && active->playbackStatus == "Playing";
    }
    void onClick() override {
      if (m_svc != nullptr) {
        m_svc->playPauseActive();
      }
    }
    std::string_view detailTab() const override { return "media"; }

  private:
    MprisService* m_svc;
  };

  class SystemTile final : public ControlTile {
  public:
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.system"); }
    static constexpr std::string_view kIcon = "activity";
    std::string_view iconOn() const override { return kIcon; }
    std::string_view iconOff() const override { return kIcon; }
    void onClick() override { openTab("system"); }
    std::function<void()> rightClickAction() override {
      return [this] { onClick(); };
    }
  };

  template <RecorderService::Mode Mode> class CaptureTile final : public ControlTile {
    using State = RecorderService::State;

  public:
    static constexpr bool kReplay = Mode == RecorderService::Mode::Replay;
    static constexpr auto kLabel = kReplay ? "control-center.tiles.replay" : "control-center.tiles.recorder";

    explicit CaptureTile(RecorderService* recorder)
        : m_recorder(recorder), m_available(recorder && RecorderService::available()) {}
    void sync() override {
      if (m_recorder) {
        m_status = m_recorder->status();
      }
    }

    bool isToggle() const override { return true; }
    bool active() const override { return m_status.mode == Mode && m_status.state != State::Idle; }
    bool enabled() const override { return active() || (m_status.state == State::Idle && m_available); }
    std::string_view disabledStatusKey() const override {
      if (m_status.state == State::Idle) {
        return ControlTile::disabledStatusKey();
      }
      return kReplay ? "control-center.tiles.recording-active" : "control-center.tiles.replay-active";
    }
    std::string_view iconOn() const override {
      if constexpr (kReplay) {
        return recording::replayGlyph(m_status);
      }
      return recording::indicator(m_status.state, true).icon;
    }
    std::string_view iconOff() const override {
      return kReplay ? pollen::desktop::ipc::recording::replayIcon
                     : recording::indicator(State::Idle, m_available).icon;
    }

    std::string defaultLabel() const override {
      if (!active()) {
        return i18n::tr(kLabel);
      }
      if constexpr (kReplay) {
        return i18n::tr(m_status.state == State::Replaying ? "bar.widgets.recorder.replay-save" : kLabel);
      }
      if (m_status.state == State::Paused) {
        return i18n::tr("control-center.tiles.paused");
      }
      return i18n::tr(m_status.state == State::Recording ? recording::indicator(m_status.state, true).title : kLabel);
    }
    std::string status() const override {
      switch (m_status.state) {
      case State::Idle:
        return ControlTile::status();
      case State::Starting:
        return i18n::tr("control-center.tiles.starting");
      case State::Stopping:
        return i18n::tr(kReplay ? "control-center.tiles.stopping" : "control-center.tiles.saving");
      case State::Recording:
      case State::Paused:
      case State::Replaying:
        return m_status.savingReplay ? i18n::tr("control-center.tiles.saving")
                                     : formatClockTime(m_status.elapsed.count());
      }
      std::unreachable();
    }

    void onClick() override {
      if (!enabled() || m_status.state == State::Stopping) {
        return;
      }
      if (active()) {
        if constexpr (kReplay) {
          if (m_status.state == State::Replaying && !m_status.savingReplay) {
            check(m_recorder->saveReplay());
          }
        } else {
          check(m_recorder->stop());
        }
        return;
      }
      // The panel owns this tile. Only the service survives the handoff to the picker.
      DeferredCall::callLater([recorder = m_recorder] {
        PanelManager::instance().closePanelForCapture([recorder] { check(recorder->start(Mode)); });
      });
    }
    std::optional<ActiveAction> activeAction() override {
      if constexpr (kReplay) {
        return ActiveAction{
            pollen::desktop::ipc::recording::replayStopIcon, "bar.widgets.recorder.replay-stop", [this] {
              if (active() && m_status.state != State::Stopping) {
                check(m_recorder->stop(Mode));
              }
            }
        };
      }
      return std::nullopt;
    }
    std::function<void()> rightClickAction() override {
      if constexpr (kReplay) {
        return {};
      }
      return [this] {
        if (m_status.state == State::Recording || m_status.state == State::Paused) {
          check(m_recorder->togglePause());
        }
      };
    }

  private:
    static void check(const RecorderService::Result& result) {
      if (!result) {
        notify::error(
            "Pollen Desktop",
            i18n::tr(kReplay ? "notifications.internal.replay-failed" : "notifications.internal.recording-failed"),
            result.error()
        );
      }
    }
    RecorderService* m_recorder;
    bool m_available;
    RecorderService::Status m_status;
  };

  using RecorderTile = CaptureTile<RecorderService::Mode::Recording>;
  using ReplayTile = CaptureTile<RecorderService::Mode::Replay>;

  class WallpaperTile final : public ControlTile {
  public:
    explicit WallpaperTile(const ConfigService* config) : m_config(config) {}
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.wallpaper"); }
    static constexpr std::string_view kIcon = "wallpaper-selector";
    std::string_view iconOn() const override { return kIcon; }
    std::string_view iconOff() const override { return kIcon; }
    void onClick() override { control_center::openWallpaperPicker(m_config); }

  private:
    const ConfigService* m_config;
  };

  class SessionTile final : public ControlTile {
  public:
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.session"); }
    static constexpr std::string_view kIcon = "shutdown";
    std::string_view iconOn() const override { return kIcon; }
    std::string_view iconOff() const override { return kIcon; }
    void onClick() override { PanelManager::instance().togglePanel("session"); }
  };

  class ClipboardTile final : public ControlTile {
  public:
    std::string defaultLabel() const override { return i18n::tr("control-center.tiles.clipboard"); }
    static constexpr std::string_view kIcon = "clipboard";
    std::string_view iconOn() const override { return kIcon; }
    std::string_view iconOff() const override { return kIcon; }
    void onClick() override { PanelManager::instance().togglePanel("clipboard"); }
  };

  using control_center::HomeCard;
  using scripting::ControlPresentation;
  using Availability = bool (*)(const Config& config);

  bool weatherEnabled(const Config& config) { return config.weather.enabled; }
  bool systemEnabled(const Config& config) { return config.system.monitor.enabled; }

  struct CardDescriptor {
    std::string_view id;
    HomeCard card;
    std::string_view labelKey;
    std::string_view icon;
    Availability isAvailable = nullptr;
  };

  constexpr auto kCards = std::to_array<CardDescriptor>({
      {"clock", HomeCard::Clock, "control-center.home.cards.clock", "clock"},
      {"battery", HomeCard::Battery, "control-center.home.cards.battery", "battery-charging-2"},
      {"weather", HomeCard::Weather, "control-center.home.cards.weather", WeatherTile::kIcon, weatherEnabled},
      {"calendar", HomeCard::Calendar, "control-center.home.cards.calendar", "calendar-event"},
      {"media", HomeCard::Media, "control-center.home.cards.media", "disc"},
      {"profile", HomeCard::Profile, "control-center.home.cards.profile", "user"},
      {"volume", HomeCard::Volume, "control-center.home.cards.volume", "volume"},
      {"microphone", HomeCard::Microphone, "control-center.home.cards.microphone", "microphone"},
      {"brightness", HomeCard::Brightness, "control-center.home.cards.brightness", "brightness-high"},
      {"spacer", HomeCard::Spacer, "control-center.home.cards.spacer", "spacing-vertical"},
      {"system", HomeCard::System, "control-center.home.cards.system", "activity-heartbeat", systemEnabled},
  });

  struct TileDescriptor {
    std::string_view id;
    std::string_view labelKey;
    std::string_view icon;
    Availability isAvailable = nullptr;
    std::unique_ptr<ControlTile> (*create)(const ControlCenterServices& services) = nullptr;
  };

  template <typename T, auto... ServiceMembers> constexpr TileDescriptor tile(TileDescriptor descriptor) {
    descriptor.create = [](const ControlCenterServices& services) -> std::unique_ptr<ControlTile> {
      return std::make_unique<T>((services.*ServiceMembers)...);
    };
    return descriptor;
  }

  constexpr auto kTiles = std::to_array<TileDescriptor>({
      tile<WifiTile, &ControlCenterServices::network>({
          .id = "tile:wifi",
          .labelKey = "control-center.tiles.wifi",
          .icon = WifiTile::kIconOn,
      }),
      tile<BluetoothTile, &ControlCenterServices::bluetooth>({
          .id = "tile:bluetooth",
          .labelKey = "control-center.tiles.bluetooth",
          .icon = BluetoothTile::kIconOn,
      }),
      tile<NightlightTile, &ControlCenterServices::nightLight, &ControlCenterServices::wayland>({
          .id = "tile:nightlight",
          .labelKey = "control-center.tiles.nightlight",
          .icon = NightlightTile::kIconOff,
      }),
      tile<NotificationTile, &ControlCenterServices::notifications>({
          .id = "tile:notification",
          .labelKey = "control-center.tiles.notification",
          .icon = NotificationTile::kIconOff,
      }),
      tile<DarkModeTile, &ControlCenterServices::theme>({
          .id = "tile:dark_mode",
          .labelKey = "control-center.tiles.appearance",
          .icon = DarkModeTile::kIcon,
      }),
      tile<IdleInhibitorTile, &ControlCenterServices::idleInhibitor>({
          .id = "tile:caffeine",
          .labelKey = "control-center.tiles.caffeine",
          .icon = IdleInhibitorTile::kIconOff,
      }),
      tile<AudioTile, &ControlCenterServices::audio>({
          .id = "tile:audio",
          .labelKey = "control-center.tiles.audio",
          .icon = AudioTile::kIconOff,
      }),
      tile<MicMuteTile, &ControlCenterServices::audio>({
          .id = "tile:mic_mute",
          .labelKey = "control-center.tiles.mic-mute",
          .icon = MicMuteTile::kIconOff,
      }),
      tile<PowerProfileTile, &ControlCenterServices::powerProfiles>({
          .id = "tile:power_profile",
          .labelKey = "control-center.tiles.power-profile",
          .icon = PowerProfileTile::kIconOff,
      }),
      tile<MediaTile, &ControlCenterServices::mpris>({
          .id = "tile:media",
          .labelKey = "control-center.tiles.media",
          .icon = MediaTile::kIconOff,
      }),
      tile<WeatherTile, &ControlCenterServices::weather>({
          .id = "tile:weather",
          .labelKey = "control-center.tiles.weather",
          .icon = WeatherTile::kIcon,
          .isAvailable = weatherEnabled,
      }),
      tile<SystemTile>({
          .id = "tile:system",
          .labelKey = "control-center.tiles.system",
          .icon = SystemTile::kIcon,
          .isAvailable = systemEnabled,
      }),
      tile<KeyboardLayoutTile, &ControlCenterServices::platform, &ControlCenterServices::config>({
          .id = "tile:keyboard_layout",
          .labelKey = "control-center.tiles.keyboard-layout",
          .icon = KeyboardLayoutTile::kIcon,
      }),
      tile<RecorderTile, &ControlCenterServices::recorder>({
          .id = "tile:recorder",
          .labelKey = RecorderTile::kLabel,
          .icon = pollen::desktop::ipc::recording::widgetIcon,
      }),
      tile<ReplayTile, &ControlCenterServices::recorder>({
          .id = "tile:replay",
          .labelKey = ReplayTile::kLabel,
          .icon = pollen::desktop::ipc::recording::replayIcon,
      }),
      tile<WallpaperTile, &ControlCenterServices::config>({
          .id = "tile:wallpaper",
          .labelKey = "control-center.tiles.wallpaper",
          .icon = WallpaperTile::kIcon,
      }),
      tile<SessionTile>({
          .id = "tile:session",
          .labelKey = "control-center.tiles.session",
          .icon = SessionTile::kIcon,
      }),
      tile<ClipboardTile>({
          .id = "tile:clipboard",
          .labelKey = "control-center.tiles.clipboard",
          .icon = ClipboardTile::kIcon,
          .isAvailable = [](const Config& config) { return config.shell.clipboardEnabled; },
      }),
  });
} // namespace

std::vector<ControlRegistry::CatalogEntry> ControlRegistry::catalog(const Config& config) {
  auto& registry = scripting::PluginRegistry::instance();
  registry.ensureScanned();
  const auto plugins = registry.entriesOfKind(scripting::PluginEntryKind::Control);
  std::vector<CatalogEntry> result;
  result.reserve(kCards.size() + kTiles.size() + plugins.size());
  const auto addBuiltins = [&](const auto& descriptors, ControlPresentation presentation) {
    for (const auto& descriptor : descriptors) {
      result.push_back({
          .id = std::string(descriptor.id),
          .label = i18n::tr(descriptor.labelKey),
          .icon = std::string(descriptor.icon),
          .presentation = presentation,
          .available = !descriptor.isAvailable || descriptor.isAvailable(config),
      });
    }
  };
  addBuiltins(kCards, ControlPresentation::Card);
  addBuiltins(kTiles, ControlPresentation::Tile);
  for (const auto& plugin : plugins) {
    result.push_back({
        .id = plugin.fullId(),
        .label = std::format("{} · {}", plugin.manifest->name, plugin.entry->id),
        .icon = plugin.manifest->icon.empty() ? "puzzle" : plugin.manifest->icon,
        .presentation = plugin.entry->controlPresentation,
        .available = true,
    });
  }
  return result;
}

std::optional<control_center::HomeCard> ControlRegistry::card(std::string_view id) {
  const auto* const it = std::ranges::find(kCards, id, &CardDescriptor::id);
  if (it == kCards.end()) {
    return std::nullopt;
  }
  return it->card;
}

std::unique_ptr<ControlTile> ControlRegistry::createTile(std::string_view id, const ControlCenterServices& services) {
  const auto* const it = std::ranges::find(kTiles, id, &TileDescriptor::id);
  if (it == kTiles.end() || (it->isAvailable && services.config && !it->isAvailable(services.config->config()))) {
    return nullptr;
  }
  return it->create(services);
}
