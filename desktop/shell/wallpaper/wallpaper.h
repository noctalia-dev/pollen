#pragma once

#include "config/config_types.h"
#include "shell/wallpaper/wallpaper_rotation.h"
#include "shell/wallpaper/wallpaper_surface.h"
#include "ui/signal.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class ConfigService;
class RenderContext;
class SharedTextureCache;
class WaylandConnection;
struct PointerEvent;
struct WaylandOutput;
struct wl_output;

namespace pollen::desktop::theme {
  class ThemeService;
}

class Wallpaper {
public:
  Wallpaper(
      WaylandConnection& wayland, ConfigService& config, RenderContext& renderContext, SharedTextureCache& textureCache,
      const pollen::desktop::theme::ThemeService& themeService
  );

  // Warm the shared texture cache while desktop services start, before creating any layers.
  void preload();
  // Follows the config from here on and applies startup automation. Outputs must be enumerated; their surfaces are
  // created by the next onOutputChange(), which does nothing before this.
  void initialize();
  // Let the background draw before a foreground layer first maps on this output.
  void holdUntilReady(wl_output* output, Surface& foreground);
  void onOutputChange();
  // Mark an output as driven by an external wallpaper source (e.g. an mpvpaper plugin):
  // its Background surface is torn down so the external surface shows through. Runtime-only
  // (not persisted) — it clears on restart and is re-asserted by the owner.
  void setOutputExternallyManaged(const std::string& connector, bool managed);
  [[nodiscard]] std::vector<WallpaperChange> onStateChange();
  void onGpuResourcesInvalidated();
  // Apply and persist a wallpaper image. nullopt connector targets all connected
  // outputs plus the default. Returns false if the path does not exist or the
  // connector is unknown. Shared by the wallpaper-set IPC handler and plugin scripts.
  bool applyWallpaperImage(
      const std::optional<std::string>& connector, std::string_view path,
      std::optional<std::string_view> callerCwd = std::nullopt
  );
  bool onPointerEvent(const PointerEvent& event);

  using Preview = WallpaperSurface::Preview;
  Preview preview(wl_output* output) const;
  // True while any output decodes an incoming wallpaper or runs its transition.
  [[nodiscard]] bool changeInProgress() const;

  [[nodiscard]] WallpaperRotation& rotation() noexcept { return m_rotation; }

  // A preview can change as soon as the target texture is ready, before the transition finishes.
  Signal<>& changed() noexcept { return m_changed; }

private:
  void reload();
  void syncSurfaces();
  WallpaperRotation::Outputs shownOutputs() const;
  void createSurface(const WaylandOutput& output);

  WaylandConnection& m_wayland;
  ConfigService& m_config;
  RenderContext& m_renderContext;
  SharedTextureCache& m_textureCache;
  bool m_wallpaperEnabled = false;
  WallpaperConfig m_lastWallpaperConfig{};
  WallpaperEffectPicker m_effectPicker;
  // Startup automation runs before surfaces exist, so onStateChange() cannot derive
  // per-connector changes from them; it reports these instead.
  std::vector<WallpaperChange> m_pendingStartupChanges;
  Signal<>::ScopedConnection m_paletteConn;
  Signal<> m_changed;
  std::vector<std::unique_ptr<WallpaperSurface>> m_surfaces;
  std::unordered_set<std::string> m_externallyManagedOutputs;
  WallpaperRotation m_rotation;
};
