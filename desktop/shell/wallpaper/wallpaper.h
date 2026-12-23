#pragma once

#include "config/config_types.h"
#include "render/core/shared_texture_cache.h"
#include "shell/render/wallpaper_types.h"
#include "shell/wallpaper/wallpaper_rotation.h"
#include "ui/signal.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

class ConfigService;
class IpcService;
class RenderContext;
class WaylandConnection;
enum class WallpaperTransitionDirection;
struct WallpaperInstance;
struct PointerEvent;
struct WaylandOutput;
struct wl_output;
struct wl_surface;

namespace pollen::desktop::theme {
  class ThemeService;
}

class Wallpaper {
public:
  Wallpaper(
      WaylandConnection& wayland, ConfigService& config, RenderContext& renderContext, SharedTextureCache& textureCache,
      const pollen::desktop::theme::ThemeService& themeService
  );
  ~Wallpaper();

  // Follows the config from here on and applies startup automation. Outputs must be enumerated; their surfaces are
  // created by the next onOutputChange(), which does nothing before this.
  void initialize();
  void onOutputChange();
  // Mark an output as driven by an external wallpaper source (e.g. an mpvpaper plugin):
  // its Background surface is torn down so the external surface shows through. Runtime-only
  // (not persisted) — it clears on restart and is re-asserted by the owner.
  void setOutputExternallyManaged(const std::string& connector, bool managed);
  [[nodiscard]] std::vector<WallpaperChange> onStateChange();
  void onGpuResourcesInvalidated();
  void registerIpc(IpcService& ipc);
  // Apply and persist a wallpaper image. nullopt connector targets all connected
  // outputs plus the default. Returns false if the path does not exist or the
  // connector is unknown. Shared by the wallpaper-set IPC handler and plugin scripts.
  bool applyWallpaperImage(const std::optional<std::string>& connector, const std::string& path);
  bool onPointerEvent(const PointerEvent& event);

  struct Preview {
    TextureHandle texture;
    Color background = rgba(0, 0, 0, 0);
  };
  Preview preview(wl_output* output) const;
  // True while any output decodes an incoming wallpaper or runs its transition.
  [[nodiscard]] bool changeInProgress() const;

  [[nodiscard]] WallpaperRotation& rotation() noexcept { return m_rotation; }

  // A preview can change as soon as the target texture is ready, before the transition finishes.
  Signal<>& changed() noexcept { return m_changed; }

private:
  bool isConnectorKnown(std::string_view connector) const;
  // Persist a resolved image path to a single connector, or to every connected
  // output plus the default when no connector is given.
  void applyResolvedWallpaper(const std::optional<std::string>& connector, const std::string& resolvedPath);
  void reload();
  void syncInstances();
  WallpaperRotation::Outputs shownOutputs() const;
  void createInstance(const WaylandOutput& output);
  bool loadWallpaper(WallpaperInstance& instance, const std::string& path);
  void onImageChanged(WallpaperInstance& instance);
  TextureCoverage textureCoverage(const WallpaperInstance& instance) const;
  // Re-targets every leased image of the instance after an output or fill mode change.
  void refreshTextureCoverage(WallpaperInstance& instance);
  void startTransition(WallpaperInstance& instance);
  void startTransitionAnimation(WallpaperInstance& instance, float fromTime, WallpaperTransitionDirection direction);
  void finishTransition(WallpaperInstance& instance);
  void promotePendingWallpaper(WallpaperInstance& instance);
  void discardPendingWallpaper(WallpaperInstance& instance);
  bool runQueuedWallpaper(WallpaperInstance& instance);
  void updateRendererState(WallpaperInstance& instance);

  WaylandConnection& m_wayland;
  ConfigService& m_config;
  RenderContext& m_renderContext;
  SharedTextureCache& m_textureCache;
  bool m_wallpaperEnabled = false;
  WallpaperConfig m_lastWallpaperConfig{};
  bool m_syncedPickValid = false;
  WallpaperTransition m_syncedTransition = WallpaperTransition::Fade;
  TransitionParams m_syncedParams{};
  // Startup automation runs before instances exist, so onStateChange() cannot derive
  // per-connector changes from them; it reports these instead.
  std::vector<WallpaperChange> m_pendingStartupChanges;
  Signal<>::ScopedConnection m_paletteConn;
  Signal<> m_changed;
  std::vector<std::unique_ptr<WallpaperInstance>> m_instances;
  std::unordered_set<std::string> m_externallyManagedOutputs;
  WallpaperRotation m_rotation;
};
