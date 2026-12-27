#include "shell/wallpaper/wallpaper_surface.h"

#include "config/config_service.h"
#include "core/log.h"
#include "core/timer_manager.h"
#include "render/animation/animation.h"
#include "render/backend/render_backend.h"
#include "render/core/render_styles.h"
#include "render/render_context.h"
#include "shell/render/wallpaper_node.h"
#include "shell/wallpaper/wallpaper_geometry.h"
#include "shell/wallpaper/wallpaper_paths.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/palette.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <string_view>
#include <utility>

namespace {

  constexpr Logger kLog("wallpaper");
  constexpr Easing kTransitionEasing = Easing::EaseInOutCubic;

  LayerSurfaceConfig backgroundSurfaceConfig() {
    return {
        .nameSpace = "pollen-wallpaper",
        .layer = LayerShellLayer::Background,
        .anchor = LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
        .width = 0,
        .height = 0,
        .exclusiveZone = -1,
    };
  }

  // The output is null once it is gone.
  Color resolveFillColor(const WallpaperConfig& config, const WaylandOutput* output) {
    const ColorSpec* fillColor = nullptr;
    const auto* ovr = output != nullptr ? wallpaper::findWallpaperMonitorOverride(config, *output) : nullptr;
    if (ovr != nullptr && ovr->fillColor) {
      fillColor = &*ovr->fillColor;
    } else if (config.fillColor) {
      fillColor = &*config.fillColor;
    }

    if (fillColor == nullptr) {
      return rgba(0.0F, 0.0F, 0.0F, 0.0F);
    }
    return resolveColorSpec(*fillColor);
  }

  bool parseColorPath(std::string_view path, Color& out) {
    constexpr std::string_view kPrefix = "color:";
    if (!path.starts_with(kPrefix)) {
      return false;
    }
    return tryParseHexColor(path.substr(kPrefix.size()), out);
  }

} // namespace

WallpaperSurface::WallpaperSurface(
    const WaylandOutput& output, WaylandConnection& wayland, ConfigService& config, RenderContext& renderContext,
    SharedTextureCache& textureCache, WallpaperEffectPicker& effectPicker, Signal<>& previewChanged
)
    : m_wayland(wayland), m_config(config), m_renderContext(renderContext), m_textureCache(textureCache),
      m_effectPicker(effectPicker), m_previewChanged(previewChanged), m_outputName(output.name),
      m_output(output.output), m_connectorName(output.connectorName), m_surface(wayland, backgroundSurfaceConfig()) {
  m_surface.setRenderContext(&m_renderContext);
  m_surface.setClickThrough(true);

  m_sceneRoot = ui::node({});
  m_sceneRoot->setAnimationManager(&m_animations);
  m_fillNode = static_cast<Box*>(m_sceneRoot->addChild(ui::box({})));
  m_wallpaperNode = static_cast<WallpaperNode*>(m_sceneRoot->addChild(std::make_unique<WallpaperNode>()));
  m_surface.setSceneRoot(m_sceneRoot.get());

  m_surface.setConfigureCallback([this](std::uint32_t width, std::uint32_t height) {
    onConfigure(static_cast<float>(width), static_cast<float>(height));
  });
  m_surface.setAnimationManager(&m_animations);
  m_surface.setUpdateCallback([this] { syncNodes(); });
  m_surface.holdFirstFrameUntil([this] {
    if (m_queued) {
      return false;
    }
    // Redraw requests made here run after this background render, even when the dock queued its frame first.
    m_firstFrameReady->emit();
    m_firstFrameReady.reset();
    return true;
  });
}

WallpaperSurface::~WallpaperSurface() = default;

void WallpaperSurface::holdUntilReady(Surface& foreground) {
  if (!m_firstFrameReady) {
    return;
  }
  // The foreground owns both wakeups until it maps or goes away. A slow or missing
  // background must never leave the desktop without a usable bar.
  struct Wait {
    Timer timeout;
    Signal<>::ScopedConnection ready;
  };
  auto wait = std::make_shared<Wait>();
  wait->timeout.start(std::chrono::milliseconds(250), [&foreground] { foreground.requestRedraw(); });
  wait->ready = m_firstFrameReady->connect([&foreground, &timeout = wait->timeout] {
    timeout.stop();
    foreground.requestRedraw();
  });
  foreground.holdFirstFrameUntil([wait] { return !wait->timeout.active(); });
}

bool WallpaperSurface::initialize() {
  if (!m_surface.initialize(m_output)) {
    return false;
  }
  // Output geometry is already known. Start decoding while the other desktop layers are created.
  show(m_config.wallpaper().pathFor(m_connectorName));
  return true;
}

void WallpaperSurface::onConfigure(float width, float height) {
  m_sceneRoot->setSize(width, height);
  m_fillNode->setPosition(0.0F, 0.0F);
  m_fillNode->setSize(width, height);
  m_wallpaperNode->setPosition(0.0F, 0.0F);
  m_wallpaperNode->setSize(width, height);

  refreshTextureCoverage();
  if (!runQueued()) {
    syncNodes();
  }
}

WallpaperSurface::Preview WallpaperSurface::preview() const {
  const Color fill = m_fillNode->style().fill;
  if (m_queued) {
    if (m_queued->kind == WallpaperSourceKind::Color) {
      return {.texture = {}, .background = m_queued->color};
    }
    if (const auto texture = m_queued->image.texture(); texture.valid()) {
      return {.texture = texture, .background = fill};
    }
  }
  // Both sources stay alive during a fade. Preview the destination, including when the fade reverses.
  const bool incoming = m_transitioning && m_transitionDirection == Direction::Forward;
  const Source& source = incoming ? m_next : m_current;
  // Without a wallpaper, m_current can be the transparent color a startup transition begins from.
  const bool showsColor = source.kind == WallpaperSourceKind::Color && !source.path.empty();
  return {.texture = source.image.texture(), .background = showsColor ? source.color : fill};
}

TextureCoverage WallpaperSurface::textureCoverage() const {
  return wallpaperTextureCoverage(m_wayland.outputs(), m_outputName, m_config.config().wallpaper.fillMode);
}

void WallpaperSurface::refreshTextureCoverage() {
  const TextureCoverage coverage = textureCoverage();
  m_current.image.setCoverage(coverage);
  m_next.image.setCoverage(coverage);
  if (m_queued) {
    m_queued->image.setCoverage(coverage);
  }
}

void WallpaperSurface::refresh() {
  syncNodes();
  m_surface.requestRedraw();
}

// ── Wallpaper loading & transitions ──────────────────────────────────────────

bool WallpaperSurface::clear() {
  if (m_current.path.empty() && m_next.path.empty() && !m_queued) {
    return false;
  }
  if (m_transitionAnimId != 0) {
    m_animations.cancel(m_transitionAnimId);
    m_transitionAnimId = 0;
  }
  m_current = Source{};
  m_next = Source{};
  m_queued.reset();
  m_transitionTime = 0.0F;
  m_transitioning = false;
  m_transitionDirection = Direction::Forward;
  refresh();
  m_previewChanged.emit();
  return true;
}

bool WallpaperSurface::show(const std::string& path) {
  if (path.empty()) {
    return clear();
  }
  if (m_queued && m_queued->path == path) {
    return false;
  }
  const bool hadQueue = m_queued.has_value();
  m_queued.reset();
  if (m_transitioning) {
    // Turning back to either end of the running transition only changes its direction.
    if (path == m_current.path || path == m_next.path) {
      const Direction direction = path == m_current.path ? Direction::Reverse : Direction::Forward;
      if (m_transitionDirection == direction) {
        return hadQueue;
      }
      startTransitionAnimation(m_transitionTime, direction);
      return true;
    }
  } else if (path == m_current.path) {
    return hadQueue;
  }

  kLog.info("changing {} → {}", m_connectorName, path);
  Source source{.path = path};
  if (parseColorPath(path, source.color)) {
    source.kind = WallpaperSourceKind::Color;
  } else {
    source.image = m_textureCache.acquire(
        SharedTextureRequest{.path = path, .coverage = textureCoverage()}, &m_renderContext.backend(),
        [this] { onImageChanged(); }
    );
    if (source.image.empty() || source.image.failed()) {
      kLog.warn("failed to load {}", path);
      return false;
    }
  }
  m_queued = std::move(source);

  runQueued();
  return true;
}

void WallpaperSurface::onImageChanged() {
  if (runQueued()) {
    return;
  }
  // A coverage change or GPU reset can also replace the texture used by the preview.
  refresh();
  m_previewChanged.emit();
}

bool WallpaperSurface::runQueued() {
  // A cached image or solid color can be ready before the first configure.
  if (!m_queued || m_surface.width() == 0 || m_surface.height() == 0) {
    return false;
  }
  const bool isImage = m_queued->kind == WallpaperSourceKind::Image;
  if (isImage && m_queued->image.failed()) {
    kLog.warn("failed to load {}", m_queued->path);
    m_queued.reset();
    return false;
  }
  if (m_transitioning || (isImage && !m_queued->image.texture().valid())) {
    return false;
  }

  m_next = std::move(*m_queued);
  m_queued.reset();
  startTransition();
  return true;
}

void WallpaperSurface::startTransition() {
  const auto& config = m_config.config().wallpaper;

  if (config.transitions.empty() || (m_current.path.empty() && !config.transitionOnStartup)) {
    m_transitionDirection = Direction::Forward;
    finishTransition();
    return;
  }

  if (m_current.path.empty()) {
    m_current = Source{.kind = WallpaperSourceKind::Color, .color = rgba(0.0F, 0.0F, 0.0F, 0.0F)};
  }

  float aspectRatio = 1.777F;
  if (m_surface.height() > 0) {
    aspectRatio = static_cast<float>(m_surface.width()) / static_cast<float>(m_surface.height());
  }
  m_effect = m_effectPicker.pick(config, aspectRatio);
  startTransitionAnimation(0.0F, Direction::Forward);
}

void WallpaperSurface::startTransitionAnimation(float fromTime, Direction direction) {
  if (const auto animId = std::exchange(m_transitionAnimId, 0); animId != 0) {
    m_animations.cancel(animId);
  }

  fromTime = std::clamp(fromTime, 0.0F, 1.0F);
  const float toTime = direction == Direction::Forward ? 1.0F : 0.0F;

  m_transitioning = true;
  m_transitionDirection = direction;
  m_transitionTime = fromTime;

  const float durationMs = std::abs(toTime - fromTime) * m_config.config().wallpaper.transitionDurationMs;
  if (durationMs <= 0.0F) {
    finishTransition();
    return;
  }

  // The transition runs on its own configured duration, decoupled from the global
  // motion system: animateTimer ignores both the animation-speed multiplier and the
  // animations-enabled toggle (disabling animations must not skip the crossfade).
  m_transitionAnimId = m_animations.animateTimer(
      fromTime, toTime, durationMs, Easing::Linear,
      [this](float time) { m_transitionTime = std::clamp(time, 0.0F, 1.0F); }, [this] { finishTransition(); }
  );

  refresh();
  m_previewChanged.emit();
}

void WallpaperSurface::finishTransition() {
  const bool displayedWallpaperChanged = m_transitionDirection == Direction::Forward;
  m_transitionAnimId = 0;

  if (displayedWallpaperChanged) {
    m_current = std::move(m_next);
  }
  m_next = Source{};

  m_transitionTime = 0.0F;
  m_transitioning = false;
  m_transitionDirection = Direction::Forward;
  refresh();

  if (displayedWallpaperChanged) {
    m_previewChanged.emit();
  }

  runQueued();
}

void WallpaperSurface::syncNodes() {
  const auto& config = m_config.config().wallpaper;
  const Color fillColor = resolveFillColor(config, m_wayland.outputs().find(m_output));

  m_fillNode->setStyle(
      RoundedRectStyle{
          .fill = fillColor,
          .fillMode = FillMode::Solid,
      }
  );
  const TextureHandle currentTexture = m_current.image.texture();
  const TextureHandle nextTexture = m_next.image.texture();
  const auto coversOpaquely = [&config](const Source& source, const TextureHandle& texture) {
    if (source.kind == WallpaperSourceKind::Color) {
      return source.color.a >= 1.0F;
    }
    // Center and Fit leave the surface outside the image to the fill; the other modes cover all of it.
    const bool fillsSurface = config.fillMode != WallpaperFillMode::Center && config.fillMode != WallpaperFillMode::Fit;
    return fillsSurface && texture.opaque;
  };
  // The fill spans the whole surface beneath every source, so either it or every source drawn now must be opaque.
  const bool sourcesOpaque =
      coversOpaquely(m_current, currentTexture) && (!m_transitioning || coversOpaquely(m_next, nextTexture));
  m_surface.setOpaque(fillColor.a >= 1.0F || sourcesOpaque);
  m_wallpaperNode->setSources(
      m_current.kind, currentTexture.id, m_current.color, m_next.kind, nextTexture.id, m_next.color,
      static_cast<float>(currentTexture.width), static_cast<float>(currentTexture.height),
      static_cast<float>(nextTexture.width), static_cast<float>(nextTexture.height)
  );
  m_wallpaperNode->setTransition(m_effect.type, applyEasing(kTransitionEasing, m_transitionTime), m_effect.params);
  m_wallpaperNode->setFillMode(config.fillMode);
  m_wallpaperNode->setFillColor(fillColor);

  if (config.fillMode == WallpaperFillMode::Span) {
    m_wallpaperNode->setSpan(computeWallpaperSpanParams(m_wayland.outputs(), m_outputName));
  } else {
    m_wallpaperNode->setSpan(WallpaperSpanParams{});
  }
}
