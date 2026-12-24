#pragma once

class BluetoothService;
class BrightnessService;
class ClipboardService;
namespace umbriel {
  class DesktopState;
}
class WaylandConnection;
class ConfigService;
class EasyEffectsService;
class ExternalIpService;
class FileWatcher;
class HttpClient;
class IdleInhibitor;
class INetworkService;
class LockKeysService;
class ModemManagerService;
class MprisService;
class NotificationManager;
class PipeWireService;
class PipeWireSpectrum;
class PowerProfilesService;
class RecorderService;
class RenderContext;
class ScreenshotService;
class SystemMonitorService;
class TrayService;
class UPowerService;
class WeatherService;
class GammaService;

namespace pollen::desktop::theme {
  class ThemeService;
}
namespace scripting {
  class ScriptApiContext;
}

struct BarServices {
  umbriel::DesktopState& platform;
  WaylandConnection& wayland;
  ConfigService& config;
  RecorderService& recorder;
  NotificationManager* notifications = nullptr;
  TrayService* tray = nullptr;
  PipeWireService* audio = nullptr;
  EasyEffectsService* easyEffects = nullptr;
  UPowerService* upower = nullptr;
  SystemMonitorService* sysmon = nullptr;
  PowerProfilesService* powerProfiles = nullptr;
  INetworkService* network = nullptr;
  ModemManagerService* modem = nullptr;
  ExternalIpService* externalIp = nullptr;
  IdleInhibitor* idleInhibitor = nullptr;
  MprisService* mpris = nullptr;
  PipeWireSpectrum* audioSpectrum = nullptr;
  HttpClient* httpClient = nullptr;
  WeatherService* weather = nullptr;
  RenderContext* renderContext = nullptr;
  GammaService* nightLight = nullptr;
  pollen::desktop::theme::ThemeService* theme = nullptr;
  BluetoothService* bluetooth = nullptr;
  BrightnessService* brightness = nullptr;
  LockKeysService* lockKeys = nullptr;
  ClipboardService* clipboard = nullptr;
  FileWatcher* fileWatcher = nullptr;
  ScreenshotService* screenshots = nullptr;
  scripting::ScriptApiContext* scriptApi = nullptr;
};
