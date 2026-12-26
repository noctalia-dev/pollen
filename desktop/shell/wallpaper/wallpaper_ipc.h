#pragma once

#include <nlohmann/json_fwd.hpp>
#include <span>

class ConfigService;
class IpcService;
class Wallpaper;
class WaylandConnection;
struct WaylandOutput;

namespace wallpaper {

  nlohmann::json lockAppearance(const ConfigService& config, std::span<const WaylandOutput> outputs);
  void
  registerIpc(IpcService& ipc, const ConfigService& config, const WaylandConnection& wayland, Wallpaper& wallpaper);

} // namespace wallpaper
