#pragma once

class ConfigService;
class IpcService;
class Wallpaper;
class WaylandConnection;

namespace wallpaper {

  // Binds the wallpaper-get, wallpaper-set, wallpaper-next, wallpaper-previous and wallpaper-random commands.
  void
  registerIpc(IpcService& ipc, const ConfigService& config, const WaylandConnection& wayland, Wallpaper& wallpaper);

} // namespace wallpaper
