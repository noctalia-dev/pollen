#pragma once

#include "render/animation/animation_manager.h"
#include "render/core/color.h"
#include "render/core/shared_texture_cache.h"
#include "render/core/texture_handle.h"
#include "render/scene/node.h"
#include "shell/render/wallpaper_types.h"
#include "shell/wallpaper/wallpaper_transition.h"
#include "shell/wayland/layer_surface.h"
#include "ui/signal.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

class Box;
class ConfigService;
class RenderContext;
class WallpaperNode;
class WaylandConnection;
struct WaylandOutput;
struct wl_output;
struct wl_surface;

// One output's background surface: the wallpaper it shows, the incoming one, and the transition between them.
class WallpaperSurface {
public:
  struct Preview {
    TextureHandle texture;
    Color background = rgba(0, 0, 0, 0);
  };

  // previewChanged is emitted when preview() may return something else.
  WallpaperSurface(
      const WaylandOutput& output, WaylandConnection& wayland, ConfigService& config, RenderContext& renderContext,
      SharedTextureCache& textureCache, WallpaperEffectPicker& effectPicker, Signal<>& previewChanged
  );
  ~WallpaperSurface();

  WallpaperSurface(const WallpaperSurface&) = delete;
  WallpaperSurface& operator=(const WallpaperSurface&) = delete;

  // Start loading immediately and wait for the layer's size before starting any transition.
  [[nodiscard]] bool initialize();
  void holdUntilReady(Surface& foreground);

  std::uint32_t outputName() const noexcept { return m_outputName; }
  wl_output* output() const noexcept { return m_output; }
  const std::string& connectorName() const noexcept { return m_connectorName; }
  bool ownsSurface(wl_surface* surface) const noexcept { return m_surface.wlSurface() == surface; }

  // Changes to an image path or "color:#rrggbb"; an empty path shows only the fill color. Returns false when the
  // target stays the same or cannot be loaded.
  bool show(const std::string& path);
  // Re-targets every leased image after an output or fill mode change.
  void refreshTextureCoverage();
  // Redraws with the current config, palette and output layout.
  void refresh();

  Preview preview() const;
  // True while it decodes an incoming wallpaper or runs its transition.
  bool changeInProgress() const noexcept { return m_transitioning || m_queued.has_value(); }

private:
  enum class Direction : std::uint8_t {
    Forward,
    Reverse,
  };

  struct Source {
    std::string path;
    WallpaperSourceKind kind = WallpaperSourceKind::Image;
    Color color = rgba(0.0F, 0.0F, 0.0F, 1.0F);
    SharedTextureCache::Lease image;
  };

  bool clear();
  void onConfigure(float width, float height);
  void onImageChanged();
  TextureCoverage textureCoverage() const;
  bool runQueued();
  void startTransition();
  void startTransitionAnimation(float fromTime, Direction direction);
  void finishTransition();
  void syncNodes();

  WaylandConnection& m_wayland;
  ConfigService& m_config;
  RenderContext& m_renderContext;
  SharedTextureCache& m_textureCache;
  WallpaperEffectPicker& m_effectPicker;
  Signal<>& m_previewChanged;

  const std::uint32_t m_outputName;
  wl_output* const m_output;
  const std::string m_connectorName;

  LayerSurface m_surface;
  std::optional<Signal<>> m_firstFrameReady{std::in_place};
  AnimationManager m_animations;
  std::unique_ptr<Node> m_sceneRoot;
  Box* m_fillNode = nullptr;
  WallpaperNode* m_wallpaperNode = nullptr;

  Source m_current;
  Source m_next;
  // Keep only the latest selection. Its image can decode while the previous transition finishes.
  std::optional<Source> m_queued;

  float m_transitionTime = 0.0F;
  bool m_transitioning = false;
  Direction m_transitionDirection = Direction::Forward;
  AnimationManager::Id m_transitionAnimId = 0;
  WallpaperEffect m_effect;
};
