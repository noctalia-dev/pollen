#pragma once

#include "render/animation/animation_manager.h"
#include "shell/osd/display_labels.h"
#include "shell/wayland/layer_surface.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class ConfigService;
namespace umbriel {
  class DesktopState;
}
class IpcService;
class Box;
class Flex;
class Glyph;
class Label;
class ProgressBar;
class RenderContext;
class WaylandConnection;
struct WaylandOutput;
struct wl_output;
struct wl_surface;

enum class OsdKind : std::uint8_t {
  Volume,
  Microphone,
  Brightness,
  Wifi,
  Bluetooth,
  PowerProfile,
  Caffeine,
  NightLight,
  Dnd,
  LockKeys,
  KeyboardLayout,
  Submap,
  Media,
  MediaVolume,
  Privacy,
  KeyboardBacklight,
  Custom
};

struct OsdContent {
  OsdKind kind = OsdKind::Volume;
  std::string icon;
  std::string value;
  float progress = 0.0F;
  bool showProgress = true;
  bool overLimit = false;
  bool inactive = false;
};

// Custom OSD as requested by plugins and the osd-show IPC command. No progress hides the bar;
// a given progress is clamped to [0, 1].
OsdContent customOsdContent(std::string icon, std::string value, std::optional<double> progress, bool inactive);

class OsdOverlay {
public:
  OsdOverlay();
  ~OsdOverlay();

  OsdOverlay(const OsdOverlay&) = delete;
  OsdOverlay& operator=(const OsdOverlay&) = delete;

  void initialize(
      WaylandConnection& wayland, umbriel::DesktopState& platform, ConfigService* config, RenderContext* renderContext
  );
  void registerIpc(IpcService& ipc);
  void onOutputChange();
  void onConfigReload();
  void requestLayout();
  void requestRedraw();

  void show(const OsdContent& content);
  bool isEnabled() const noexcept;

  // True while any instance is on screen or animating into view. Callers use this to correct
  // already-visible content in place without popping up a fresh OSD.
  bool isVisible() const;

private:
  struct SurfaceMargins {
    std::int32_t top = 0;
    std::int32_t right = 0;
    std::int32_t bottom = 0;
    std::int32_t left = 0;
  };

  struct Instance {
    wl_output* output = nullptr;
    std::int32_t scale = 1;
    float uiLayoutScale = 1.0F;
    std::unique_ptr<LayerSurface> surface;
    // sceneRoot must be destroyed before `animations` — ~Node() calls cancelForOwner().
    AnimationManager animations;
    std::unique_ptr<Node> sceneRoot;
    wl_surface* wlSurface = nullptr;

    Node* card = nullptr;
    Flex* row = nullptr;
    Box* background = nullptr;
    Glyph* glyph = nullptr;
    Label* value = nullptr;
    ProgressBar* progress = nullptr;
    float progressValueMinWidth = 0.0F;
    float rowBaseX = 0.0F;
    float rowBaseY = 0.0F;
    AnimationManager::Id revealAnimId = 0;
    AnimationManager::Id hideTimerId = 0;
    float reveal = 0.0F;
    bool showPending = false;
    bool visible = false;
    float appliedCornerRadiusScale = -1.0F;

    bool active() const { return visible || showPending || revealAnimId != 0 || hideTimerId != 0; }
  };

  SurfaceMargins surfaceMarginsForPosition(
      const std::string& position, const WaylandOutput& output, std::uint32_t surfaceWidth, std::uint32_t surfaceHeight
  ) const;
  std::vector<std::string> osdMonitors() const;
  bool shouldRenderOnOutput(const WaylandOutput& output) const;
  void ensureSurfaces();
  void destroySurfaces();
  void setEnabledOverride(bool enabled);
  void prepareFrame(Instance& inst, bool needsUpdate, bool needsLayout);
  void buildScene(Instance& inst, std::uint32_t width, std::uint32_t height);
  void updateInstanceContent(Instance& inst);
  void applyReveal(Instance& inst, float reveal);
  void animateInstance(Instance& inst);
  void animateReveal(Instance& inst, bool show);

  WaylandConnection* m_wayland = nullptr;
  umbriel::DesktopState* m_platform = nullptr;
  ConfigService* m_config = nullptr;
  RenderContext* m_renderContext = nullptr;
  OsdContent m_content;
  std::string m_lastPosition;
  std::string m_lastOrientation;
  bool m_lastShowProgress = true;
  float m_lastLayoutScale = 1.0F;
  std::vector<std::string> m_lastMonitorSelectors;
  bool m_followFocusedOutput = false;
  wl_output* m_targetOutput = nullptr;
  std::optional<bool> m_runtimeEnabledOverride;
  bool m_lastConfiguredEnabled = true;
  std::vector<std::unique_ptr<Instance>> m_instances;
  DisplayLabels m_displayLabels;
};
