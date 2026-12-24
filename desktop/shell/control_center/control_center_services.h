#pragma once

class AccountsService;
class BluetoothAgent;
class BluetoothService;
class BrightnessService;
class CalendarService;
class ClipboardService;
namespace umbriel {
  class DesktopState;
}
class WaylandConnection;
class ConfigService;
class DependencyService;
class EasyEffectsService;
class ExternalIpService;
class FileWatcher;
class HttpClient;
class IdleInhibitor;
class INetworkService;
class IpcService;
class ModemManagerService;
class MprisService;
class NetworkSecretAgent;
class NotificationManager;
class PipeWireService;
class PipeWireSpectrum;
class PowerProfilesService;
class RecorderService;
class SessionActionRunner;
class SystemMonitorService;
class ThumbnailService;
class UPowerService;
class Wallpaper;
class WallpaperScanner;
class WeatherService;
class GammaService;

namespace pollen::desktop::theme {
  class ThemeService;
}
namespace scripting {
  class ScriptApiContext;
}

struct ControlCenterServices {
  NotificationManager* notifications = nullptr;
  PipeWireService* audio = nullptr;
  EasyEffectsService* easyEffects = nullptr;
  MprisService* mpris = nullptr;
  ConfigService* config = nullptr;
  HttpClient* httpClient = nullptr;
  WeatherService* weather = nullptr;
  PipeWireSpectrum* spectrum = nullptr;
  UPowerService* upower = nullptr;
  PowerProfilesService* powerProfiles = nullptr;
  RecorderService* recorder = nullptr;
  INetworkService* network = nullptr;
  ModemManagerService* modem = nullptr;
  NetworkSecretAgent* networkSecrets = nullptr;
  ExternalIpService* externalIp = nullptr;
  BluetoothService* bluetooth = nullptr;
  BluetoothAgent* bluetoothAgent = nullptr;
  BrightnessService* brightness = nullptr;
  SystemMonitorService* sysmon = nullptr;
  GammaService* nightLight = nullptr;
  pollen::desktop::theme::ThemeService* theme = nullptr;
  IdleInhibitor* idleInhibitor = nullptr;
  DependencyService* dependencies = nullptr;
  umbriel::DesktopState* platform = nullptr;
  WaylandConnection* wayland = nullptr;
  IpcService* ipc = nullptr;
  Wallpaper* wallpaper = nullptr;
  WallpaperScanner* wallpaperScanner = nullptr;
  CalendarService* calendar = nullptr;
  scripting::ScriptApiContext* scriptApi = nullptr;
  FileWatcher* fileWatcher = nullptr;
  ClipboardService* clipboard = nullptr;
  AccountsService* accounts = nullptr;
  ThumbnailService* thumbnails = nullptr;
  SessionActionRunner* session = nullptr;
};
