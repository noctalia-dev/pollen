#pragma once

#include "pollen-desktop-ipc/lock_appearance.h"

#include <map>
#include <nlohmann/json_fwd.hpp>
#include <span>
#include <string>

class ConfigService;
class IpcService;
class Wallpaper;
class WaylandConnection;
struct WaylandOutput;

namespace wallpaper {

  // The empty connector is the fallback for an unknown output.
  std::map<std::string, std::string> backgrounds(const ConfigService& config, std::span<const WaylandOutput> outputs);
  pollen::desktop::ipc::appearance::Panel lockPanel(const ConfigService& config);
  nlohmann::json lockAppearance(const ConfigService& config, std::span<const WaylandOutput> outputs);
  void
  registerIpc(IpcService& ipc, const ConfigService& config, const WaylandConnection& wayland, Wallpaper& wallpaper);

} // namespace wallpaper
