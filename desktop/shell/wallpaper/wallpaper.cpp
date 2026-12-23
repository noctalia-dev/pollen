#include "shell/wallpaper/wallpaper.h"

#include "config/config_service.h"
#include "core/log.h"
#include "core/random.h"
#include "cursor-shape-v1-client-protocol.h"
#include "ipc/ipc_service.h"
#include "render/animation/animation.h"
#include "render/backend/render_backend.h"
#include "render/core/render_styles.h"
#include "render/core/shared_texture_cache.h"
#include "render/render_context.h"
#include "shell/wallpaper/wallpaper_geometry.h"
#include "shell/wallpaper/wallpaper_instance.h"
#include "shell/wallpaper/wallpaper_paths.h"
#include "shell/wallpaper/wallpaper_rotation.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/palette.h"
#include "util/file_utils.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

using Random::randomFloat;

namespace {

  constexpr Easing kWallpaperTransitionEasing = Easing::EaseInOutCubic;

  Color defaultWallpaperColor() { return rgba(0.0F, 0.0F, 0.0F, 1.0F); }

  float transitionProgressForTime(float time) {
    return applyEasing(kWallpaperTransitionEasing, std::clamp(time, 0.0F, 1.0F));
  }

  void setTransitionTime(WallpaperInstance& instance, float time) {
    instance.transitionTime = std::clamp(time, 0.0F, 1.0F);
  }

  float transitionTargetTime(WallpaperTransitionDirection direction) {
    return direction == WallpaperTransitionDirection::Forward ? 1.0F : 0.0F;
  }

  std::optional<WallpaperTransitionDirection>
  directionForPath(const WallpaperInstance& instance, const std::string& path) {
    if (path == instance.currentPath) {
      return WallpaperTransitionDirection::Reverse;
    }

    if (path == instance.pendingPath) {
      return WallpaperTransitionDirection::Forward;
    }

    return std::nullopt;
  }

  TransitionParams randomizeParams(WallpaperTransition type, float smoothness, float aspectRatio) {
    TransitionParams params;
    params.smoothness = smoothness;
    params.aspectRatio = aspectRatio;

    switch (type) {
    case WallpaperTransition::Wipe:
      params.direction = std::floor(randomFloat(0.0F, 4.0F));
      break;
    case WallpaperTransition::Disc:
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      break;
    case WallpaperTransition::Stripes:
      params.stripeCount = std::round(randomFloat(4.0F, 24.0F));
      params.angle = randomFloat(0.0F, 360.0F);
      break;
    case WallpaperTransition::Zoom:
      break;
    case WallpaperTransition::Honeycomb:
      params.cellSize = randomFloat(0.02F, 0.06F);
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      break;
    case WallpaperTransition::Vortex:
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      break;
    case WallpaperTransition::Pixel:
      params.cellSize = randomFloat(0.02F, 0.05F);
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      break;
    case WallpaperTransition::Diamond:
      params.cellSize = randomFloat(0.0345F, 0.069F);
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      break;
    case WallpaperTransition::Golden:
      params.centerX = randomFloat(0.2F, 0.8F);
      params.centerY = randomFloat(0.2F, 0.8F);
      params.angle = randomFloat(0.0F, 360.0F);
      break;
    case WallpaperTransition::Melt:
      params.angle = randomFloat(0.0F, 360.0F);
      break;
    case WallpaperTransition::Crt:
    case WallpaperTransition::Fade:
    default:
      break;
    }

    return params;
  }

  std::optional<std::string>
  resolveWallpaperPath(std::string_view path, std::optional<std::string_view> callerCwd = std::nullopt) {
    if (path.empty()) {
      return std::nullopt;
    }
    if (path.starts_with("color:")) {
      return std::string(path);
    }
    const std::filesystem::path resolved = FileUtils::resolvePath(path, callerCwd);
    std::error_code ec;
    if (std::filesystem::is_regular_file(resolved, ec)) {
      return resolved.string();
    }
    return std::nullopt;
  }

  bool wallpaperOutputEnabled(const WallpaperConfig& config, const WaylandOutput& output) {
    if (const auto* ovr = wallpaper::findWallpaperMonitorOverride(config, output); ovr != nullptr && ovr->enabled) {
      return *ovr->enabled;
    }
    return true;
  }

  constexpr Logger kLog("wallpaper");

  Color resolveWallpaperFillColor(const WallpaperConfig& config, const WaylandOutput& output) {
    const ColorSpec* fillColor = nullptr;
    if (const auto* ovr = wallpaper::findWallpaperMonitorOverride(config, output); ovr != nullptr && ovr->fillColor) {
      fillColor = &*ovr->fillColor;
    } else if (config.fillColor) {
      fillColor = &*config.fillColor;
    }

    if (fillColor == nullptr) {
      return rgba(0.0F, 0.0F, 0.0F, 0.0F);
    }
    return resolveColorSpec(*fillColor);
  }

  bool parseColorWallpaperPath(std::string_view path, Color& out) {
    constexpr std::string_view kPrefix = "color:";
    if (!path.starts_with(kPrefix)) {
      return false;
    }
    return tryParseHexColor(path.substr(kPrefix.size()), out);
  }

} // namespace

Wallpaper::Wallpaper(
    WaylandConnection& wayland, ConfigService& config, RenderContext& renderContext, SharedTextureCache& textureCache,
    const pollen::desktop::theme::ThemeService& themeService
)
    : m_wayland(wayland), m_config(config), m_renderContext(renderContext), m_textureCache(textureCache),
      m_rotation(config, themeService, [this] { return shownOutputs(); }) {}

Wallpaper::~Wallpaper() = default;

Wallpaper::Preview Wallpaper::preview(wl_output* output) const {
  for (const auto& instance : m_instances) {
    if (output && instance->output != output) {
      continue;
    }
    const auto fill = instance->fillNode ? instance->fillNode->style().fill : rgba(0, 0, 0, 0);
    if (instance->queued) {
      const auto& source = instance->queued->source;
      if (const auto* color = std::get_if<Color>(&source)) {
        return {.texture = {}, .background = *color};
      }
      if (const auto texture = std::get<SharedTextureCache::Lease>(source).texture(); texture.valid()) {
        return {.texture = texture, .background = fill};
      }
    }
    // Both sources stay alive during a fade. Preview the destination, including when the fade reverses.
    const bool incoming =
        instance->transitioning && instance->transitionDirection == WallpaperTransitionDirection::Forward;
    Preview result{.texture = (incoming ? instance->nextImage : instance->currentImage).texture(), .background = fill};
    const auto kind = incoming ? instance->nextSourceKind : instance->currentSourceKind;
    if (kind == WallpaperSourceKind::Color && (incoming || !instance->currentPath.empty())) {
      result.background = incoming ? instance->nextColor : instance->currentColor;
    }
    return result;
  }
  return {};
}

bool Wallpaper::changeInProgress() const {
  return std::ranges::any_of(m_instances, [](const auto& inst) {
    return inst->transitioning || inst->queued.has_value();
  });
}

bool Wallpaper::onPointerEvent(const PointerEvent& event) {
  wl_surface* eventSurface = event.surface;
  if (eventSurface == nullptr) {
    eventSurface = m_wayland.lastPointerSurface();
  }
  const bool onWallpaper = eventSurface != nullptr
      && std::ranges::any_of(m_instances, [&](const auto& inst) { return inst->surface->wlSurface() == eventSurface; });
  if (!onWallpaper) {
    return false;
  }

  if (event.type == PointerEvent::Type::Enter || event.type == PointerEvent::Type::Motion) {
    const std::uint32_t serial = event.serial != 0 ? event.serial : m_wayland.lastInputSerial();
    if (serial != 0) {
      m_wayland.setCursorShape(serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    }
  }

  return true;
}

void Wallpaper::onGpuResourcesInvalidated() {
  // The texture cache re-uploads leased images after a reset; onImageChanged() applies them as they land.
  for (auto& inst : m_instances) {
    updateRendererState(*inst);
    inst->surface->requestRedraw();
  }
}

void Wallpaper::initialize() {
  // Register reload callback unconditionally so toggling enabled in config works.
  m_config.addReloadCallback([this] { reload(); }, "wallpaper");
  m_paletteConn = paletteChanged().connect([this] {
    for (auto& inst : m_instances) {
      updateRendererState(*inst);
      inst->surface->requestRedraw();
    }
  });

  m_lastWallpaperConfig = m_config.config().wallpaper;
  m_wallpaperEnabled = m_lastWallpaperConfig.enabled;
  if (!m_wallpaperEnabled) {
    kLog.info("disabled in config");
    return;
  }

  WallpaperRotation::Outputs outputs;
  for (const auto& output : m_wayland.outputs()) {
    if (output.done
        && !output.connectorName.empty()
        && output.hasUsableGeometry()
        && wallpaperOutputEnabled(m_lastWallpaperConfig, output)) {
      outputs.push_back(&output);
    }
  }
  {
    // Closing the batch calls onStateChange(), which reports these.
    ConfigService::WallpaperBatch batch(m_config);
    m_pendingStartupChanges = m_rotation.runStartupAutomation(outputs);
  }
  // Drop any that persisted nothing.
  m_pendingStartupChanges.clear();
}

WallpaperRotation::Outputs Wallpaper::shownOutputs() const {
  WallpaperRotation::Outputs shown;
  shown.reserve(m_instances.size());
  const auto& outputs = m_wayland.outputs();
  for (const auto& inst : m_instances) {
    if (const auto output = std::ranges::find(outputs, inst->outputName, &WaylandOutput::name);
        output != outputs.end()) {
      shown.push_back(&*output);
    }
  }
  return shown;
}

void Wallpaper::reload() {
  const auto& wallpaperConfig = m_config.config().wallpaper;

  if (wallpaperConfig.enabled && m_wallpaperEnabled && wallpaperConfig == m_lastWallpaperConfig) {
    return;
  }

  kLog.info("reloading config");

  m_wallpaperEnabled = wallpaperConfig.enabled;
  m_lastWallpaperConfig = wallpaperConfig;
  if (!m_wallpaperEnabled) {
    m_rotation.reset();
    m_instances.clear();
    return;
  }

  // Wallpaper remains (or becomes) enabled, sync instances without teardown
  // to avoid flickering. syncInstances handles monitor override changes
  // (adds/removes instances) without disturbing existing surfaces.
  syncInstances();

  // Refresh renderer state on all instances to pick up fill mode / smoothness
  // changes that take effect immediately without a texture reload.
  for (auto& inst : m_instances) {
    refreshTextureCoverage(*inst);
    updateRendererState(*inst);
    inst->surface->requestRedraw();
  }
}

void Wallpaper::onOutputChange() {
  if (!m_wallpaperEnabled) {
    return;
  }
  syncInstances();
  for (auto& inst : m_instances) {
    refreshTextureCoverage(*inst);
  }

  // Span fill mode maps a single image across the whole desktop, so a geometry
  // change on any output shifts the slice shown on every other output. Refresh
  // all instances; the node setters no-op when the span geometry is unchanged.
  if (m_config.config().wallpaper.fillMode == WallpaperFillMode::Span) {
    for (auto& inst : m_instances) {
      updateRendererState(*inst);
      inst->surface->requestRedraw();
    }
  }
}

std::vector<WallpaperChange> Wallpaper::onStateChange() {
  kLog.info("state file changed, checking for updates");

  m_syncedPickValid = false;

  std::vector<WallpaperChange> changes = std::exchange(m_pendingStartupChanges, {});
  for (auto& inst : m_instances) {
    auto newPath = m_config.wallpaper().pathFor(inst->connectorName);
    if (newPath.empty()) {
      if (!inst->currentPath.empty() || !inst->pendingPath.empty() || inst->queued) {
        changes.push_back({.path = newPath, .connector = inst->connectorName});
        if (inst->transitionAnimId != 0) {
          inst->animations.cancel(inst->transitionAnimId);
          inst->transitionAnimId = 0;
        }
        inst->currentImage.reset();
        inst->nextImage.reset();
        inst->queued.reset();
        inst->currentSourceKind = WallpaperSourceKind::Image;
        inst->nextSourceKind = WallpaperSourceKind::Image;
        inst->currentColor = rgba(0.0F, 0.0F, 0.0F, 1.0F);
        inst->nextColor = rgba(0.0F, 0.0F, 0.0F, 1.0F);
        inst->currentPath.clear();
        inst->pendingPath.clear();
        inst->transitionTime = 0.0F;
        inst->transitioning = false;
        inst->transitionDirection = WallpaperTransitionDirection::Forward;
        updateRendererState(*inst);
        inst->surface->requestRedraw();
        m_changed.emit();
      }
      continue;
    }

    if (loadWallpaper(*inst, newPath)) {
      changes.push_back({.path = newPath, .connector = inst->connectorName});
    }
  }

  // Any wallpaper change (manual selection, IPC, or automation) restarts the
  // rotation interval so the next automatic switch is a full interval away.
  if (!changes.empty()) {
    m_rotation.restartInterval();
  }
  return changes;
}

bool Wallpaper::isConnectorKnown(std::string_view connector) const {
  return std::ranges::any_of(m_wayland.outputs(), [&](const WaylandOutput& out) {
    return !out.connectorName.empty() && out.connectorName == connector;
  });
}

void Wallpaper::applyResolvedWallpaper(const std::optional<std::string>& connector, const std::string& resolvedPath) {
  // Per-output paths take precedence over the default, so an all-output switch must update both.
  std::vector<std::string> connectors;
  if (!connector.has_value()) {
    for (const auto& out : m_wayland.outputs()) {
      if (!out.connectorName.empty()) {
        connectors.push_back(out.connectorName);
      }
    }
  }
  m_config.setWallpaperPath(connector, resolvedPath, connectors);
}

bool Wallpaper::applyWallpaperImage(const std::optional<std::string>& connector, const std::string& path) {
  if (connector.has_value() && !isConnectorKnown(*connector)) {
    return false;
  }
  const auto resolved = resolveWallpaperPath(path);
  if (!resolved.has_value()) {
    return false;
  }
  applyResolvedWallpaper(connector, *resolved);
  return true;
}

void Wallpaper::registerIpc(IpcService& ipc) {
  auto validateOutputConnector = [this](std::string_view outputConnector) -> std::optional<std::string> {
    if (isConnectorKnown(outputConnector)) {
      return {};
    }

    std::vector<std::string> known;
    const auto& outputs = m_wayland.outputs();
    for (const auto& out : outputs) {
      if (!out.connectorName.empty()) {
        known.push_back(out.connectorName);
      }
    }
    const std::string suffix =
        known.empty() ? std::string() : std::string("; known: ") + StringUtils::join(known, ", ");
    return "unknown output \"" + std::string(outputConnector) + "\"" + suffix;
  };

  const auto switchHandler = [this, validateOutputConnector](WallpaperRotation::Pick action) {
    return [this, action, validateOutputConnector](const IpcService::Args& args) -> IpcService::Result {
      std::optional<std::string_view> connector;
      if (!args.positionals.empty()) {
        connector = args.positionals.front();
        if (auto error = validateOutputConnector(*connector)) {
          return std::unexpected(std::move(*error));
        }
      }
      switch (m_rotation.switchTo(action, connector)) {
      case WallpaperRotation::Outcome::Changed:
        return {};
      case WallpaperRotation::Outcome::NoChange:
        return "no other wallpaper available to switch to";
      case WallpaperRotation::Outcome::Unavailable:
        return std::unexpected("no wallpapers available or wallpaper disabled");
      }
      return std::unexpected("failed to switch wallpaper");
    };
  };

  ipc.bind(pollen::desktop::cli::msg::wallpaperRandom, switchHandler(WallpaperRotation::Pick::Random));
  ipc.bind(pollen::desktop::cli::msg::wallpaperNext, switchHandler(WallpaperRotation::Pick::Next));
  ipc.bind(pollen::desktop::cli::msg::wallpaperPrevious, switchHandler(WallpaperRotation::Pick::Previous));

  ipc.bind(
      pollen::desktop::cli::msg::wallpaperGet,
      [this, validateOutputConnector](const IpcService::Args& args) -> IpcService::Result {
        if (args.positionals.empty()) {
          return m_config.wallpaper().defaultPath();
        }
        const auto connector = args.positionals.front();
        if (auto error = validateOutputConnector(connector)) {
          return std::unexpected(std::move(*error));
        }
        return m_config.wallpaper().pathFor(std::string(connector));
      }
  );

  ipc.bind(
      pollen::desktop::cli::msg::wallpaperSet,
      [this, &ipc, validateOutputConnector](const IpcService::Args& args) -> IpcService::Result {
        std::optional<std::string> connector;
        if (args.positionals.size() == 2) {
          connector = args.positionals.front();
          if (auto error = validateOutputConnector(*connector)) {
            return std::unexpected(std::move(*error));
          }
        }
        const auto resolved = resolveWallpaperPath(args.positionals.back(), ipc.callerCwd());
        if (!resolved) {
          return std::unexpected("path does not exist or is not a regular file");
        }
        applyResolvedWallpaper(connector, *resolved);
        return {};
      }
  );
}

void Wallpaper::syncInstances() {
  const auto& outputs = m_wayland.outputs();

  // Remove instances for outputs that no longer exist or are now disabled by monitor override
  std::erase_if(m_instances, [&](const auto& inst) {
    const auto* output = [&] -> const WaylandOutput* {
      for (const auto& out : outputs) {
        if (out.name == inst->outputName) {
          return &out;
        }
      }
      return nullptr;
    }();

    if (output == nullptr) {
      kLog.info("removing instance for output {} (disconnected)", inst->outputName);
      return true;
    }
    if (!output->done || !output->hasUsableGeometry()) {
      kLog.info("removing instance for output {} (geometry unavailable)", inst->outputName);
      return true;
    }

    // Check if a monitor override now disables this output
    if (!wallpaperOutputEnabled(m_config.config().wallpaper, *output)) {
      kLog.info("removing instance for {}: disabled by monitor override", output->connectorName);
      return true;
    }

    // An external wallpaper source (e.g. mpvpaper plugin) now owns this output
    if (m_externallyManagedOutputs.contains(output->connectorName)) {
      kLog.info("removing instance for {}: managed by external source", output->connectorName);
      return true;
    }

    return false;
  });

  // Create instances for new outputs
  for (const auto& output : outputs) {
    if (!output.done || output.connectorName.empty() || !output.hasUsableGeometry()) {
      continue;
    }

    bool exists =
        std::ranges::any_of(m_instances, [&output](const auto& inst) { return inst->outputName == output.name; });
    if (exists) {
      continue;
    }

    if (!wallpaperOutputEnabled(m_config.config().wallpaper, output)) {
      kLog.info("skipping {} ({}): disabled by monitor override", output.connectorName, output.description);
      continue;
    }
    if (m_externallyManagedOutputs.contains(output.connectorName)) {
      kLog.info("skipping {} ({}): managed by external source", output.connectorName, output.description);
      continue;
    }

    createInstance(output);
  }
}

void Wallpaper::setOutputExternallyManaged(const std::string& connector, bool managed) {
  if (connector.empty()) {
    return;
  }
  const bool changed =
      managed ? m_externallyManagedOutputs.insert(connector).second : (m_externallyManagedOutputs.erase(connector) > 0);
  if (changed && m_wallpaperEnabled) {
    syncInstances();
  }
}

void Wallpaper::createInstance(const WaylandOutput& output) {
  auto wallpaperPath = m_config.wallpaper().pathFor(output.connectorName);
  kLog.info("creating on {} ({}), path={}", output.connectorName, output.description, wallpaperPath);

  auto instance = std::make_unique<WallpaperInstance>();
  instance->outputName = output.name;
  instance->output = output.output;
  instance->connectorName = output.connectorName;
  instance->description = output.description;

  auto surfaceConfig = LayerSurfaceConfig{
      .nameSpace = "pollen-wallpaper",
      .layer = LayerShellLayer::Background,
      .anchor = LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
      .width = 0,
      .height = 0,
      .exclusiveZone = -1,
  };

  instance->surface = std::make_unique<LayerSurface>(m_wayland, std::move(surfaceConfig));
  instance->surface->setRenderContext(&m_renderContext);
  instance->surface->setClickThrough(true);

  instance->sceneRoot = ui::node({});
  instance->sceneRoot->setAnimationManager(&instance->animations);
  auto fillNode = ui::box({});
  instance->fillNode = static_cast<Box*>(instance->sceneRoot->addChild(std::move(fillNode)));
  auto wallpaperNode = std::make_unique<WallpaperNode>();
  instance->wallpaperNode = static_cast<WallpaperNode*>(instance->sceneRoot->addChild(std::move(wallpaperNode)));
  instance->surface->setSceneRoot(instance->sceneRoot.get());

  auto* inst = instance.get();
  instance->surface->setConfigureCallback([this, inst](std::uint32_t width, std::uint32_t height) {
    const auto sw = static_cast<float>(width);
    const auto sh = static_cast<float>(height);
    inst->sceneRoot->setSize(sw, sh);
    inst->fillNode->setPosition(0.0F, 0.0F);
    inst->fillNode->setSize(sw, sh);
    inst->wallpaperNode->setPosition(0.0F, 0.0F);
    inst->wallpaperNode->setSize(sw, sh);

    refreshTextureCoverage(*inst);
    const std::string path = m_config.wallpaper().pathFor(inst->connectorName);
    if (inst->currentPath.empty() && !path.empty()) {
      loadWallpaper(*inst, path);
    } else {
      updateRendererState(*inst);
    }
  });

  instance->surface->setAnimationManager(&instance->animations);

  instance->surface->setUpdateCallback([this, inst] { updateRendererState(*inst); });

  instance->surface->holdFirstFrameUntil([inst] { return !inst->queued; });

  if (!instance->surface->initialize(output.output)) {
    kLog.warn("failed to initialize surface for output {}", output.name);
    return;
  }

  m_instances.push_back(std::move(instance));
}

TextureCoverage Wallpaper::textureCoverage(const WallpaperInstance& instance) const {
  return wallpaperTextureCoverage(m_wayland.outputs(), instance.outputName, m_config.config().wallpaper.fillMode);
}

void Wallpaper::refreshTextureCoverage(WallpaperInstance& instance) {
  const TextureCoverage coverage = textureCoverage(instance);
  instance.currentImage.setCoverage(coverage);
  instance.nextImage.setCoverage(coverage);
  if (instance.queued) {
    if (auto* image = std::get_if<SharedTextureCache::Lease>(&instance.queued->source)) {
      image->setCoverage(coverage);
    }
  }
}

// ── Wallpaper loading & transitions ──────────────────────────────────────────

bool Wallpaper::loadWallpaper(WallpaperInstance& instance, const std::string& path) {
  if (instance.queued && instance.queued->path == path) {
    return false;
  }
  const bool hadQueue = instance.queued.has_value();
  instance.queued.reset();
  if (instance.transitioning) {
    if (const auto direction = directionForPath(instance, path)) {
      if (instance.transitionDirection == *direction) {
        return hadQueue;
      }
      startTransitionAnimation(instance, instance.transitionTime, *direction);
      return true;
    }
  } else if (path == instance.currentPath) {
    return hadQueue;
  }

  kLog.info("changing {} → {}", instance.connectorName, path);
  Color color;
  if (parseColorWallpaperPath(path, color)) {
    instance.queued.emplace(path, color);
  } else {
    SharedTextureCache::Lease image = m_textureCache.acquire(
        SharedTextureRequest{.path = path, .coverage = textureCoverage(instance)}, &m_renderContext.backend(),
        [this, inst = &instance] { onImageChanged(*inst); }
    );
    if (image.empty() || image.failed()) {
      kLog.warn("failed to load {}", path);
      return false;
    }
    instance.queued.emplace(path, std::move(image));
  }

  runQueuedWallpaper(instance);
  return true;
}

void Wallpaper::onImageChanged(WallpaperInstance& instance) {
  if (runQueuedWallpaper(instance)) {
    return;
  }
  // A coverage change or GPU reset can also replace the texture used by the preview.
  updateRendererState(instance);
  instance.surface->requestRedraw();
  m_changed.emit();
}

bool Wallpaper::runQueuedWallpaper(WallpaperInstance& instance) {
  if (!instance.queued) {
    return false;
  }
  auto& selection = *instance.queued;
  auto* image = std::get_if<SharedTextureCache::Lease>(&selection.source);
  if (image && image->failed()) {
    kLog.warn("failed to load {}", selection.path);
    instance.queued.reset();
    return false;
  }
  if (instance.transitioning || (image && !image->texture().valid())) {
    return false;
  }

  instance.pendingPath = std::move(selection.path);
  instance.nextSourceKind = image ? WallpaperSourceKind::Image : WallpaperSourceKind::Color;
  instance.nextImage = image ? std::move(*image) : SharedTextureCache::Lease{};
  instance.nextColor = image ? defaultWallpaperColor() : std::get<Color>(selection.source);
  instance.queued.reset();
  startTransition(instance);
  return true;
}

void Wallpaper::startTransition(WallpaperInstance& instance) {
  const auto& wpConfig = m_config.config().wallpaper;

  if (wpConfig.transitions.empty() || (instance.currentPath.empty() && !wpConfig.transitionOnStartup)) {
    instance.transitionDirection = WallpaperTransitionDirection::Forward;
    finishTransition(instance);
    return;
  }

  if (instance.currentPath.empty()) {
    instance.currentSourceKind = WallpaperSourceKind::Color;
    instance.currentImage.reset();
    instance.currentColor = rgba(0.0F, 0.0F, 0.0F, 0.0F);
  }

  float aspectRatio = 1.777F;
  if (instance.surface->height() > 0) {
    aspectRatio = static_cast<float>(instance.surface->width()) / static_cast<float>(instance.surface->height());
  }

  WallpaperTransition picked;
  TransitionParams params;
  if (wpConfig.syncTransitions && m_syncedPickValid) {
    picked = m_syncedTransition;
    params = m_syncedParams;
    params.aspectRatio = aspectRatio;
  } else {
    const auto& transitions = wpConfig.transitions;
    picked =
        transitions[static_cast<std::size_t>(std::floor(randomFloat(0.0F, static_cast<float>(transitions.size()))))];
    params = randomizeParams(picked, wpConfig.edgeSmoothness, aspectRatio);
    if (wpConfig.syncTransitions) {
      m_syncedTransition = picked;
      m_syncedParams = params;
      m_syncedPickValid = true;
    }
  }
  instance.activeTransition = picked;
  instance.transitionParams = params;
  startTransitionAnimation(instance, 0.0F, WallpaperTransitionDirection::Forward);
}

void Wallpaper::startTransitionAnimation(
    WallpaperInstance& instance, float fromTime, WallpaperTransitionDirection direction
) {
  if (const auto animId = std::exchange(instance.transitionAnimId, 0); animId != 0) {
    instance.animations.cancel(animId);
  }

  const auto& wpConfig = m_config.config().wallpaper;
  fromTime = std::clamp(fromTime, 0.0F, 1.0F);
  const float toTime = transitionTargetTime(direction);

  instance.transitioning = true;
  instance.transitionDirection = direction;
  setTransitionTime(instance, fromTime);

  const float durationMs = std::abs(toTime - fromTime) * wpConfig.transitionDurationMs;
  if (durationMs <= 0.0F) {
    setTransitionTime(instance, toTime);
    finishTransition(instance);
    return;
  }

  auto* inst = &instance;
  // The transition runs on its own configured duration, decoupled from the global
  // motion system: animateTimer ignores both the animation-speed multiplier and the
  // animations-enabled toggle (disabling animations must not skip the crossfade).
  instance.transitionAnimId = instance.animations.animateTimer(
      fromTime, toTime, durationMs, Easing::Linear, [inst](float time) { setTransitionTime(*inst, time); },
      [this, inst] { finishTransition(*inst); }
  );

  updateRendererState(instance);
  instance.surface->requestRedraw();
  m_changed.emit();
}

void Wallpaper::finishTransition(WallpaperInstance& instance) {
  const bool displayedWallpaperChanged = instance.transitionDirection == WallpaperTransitionDirection::Forward;
  instance.transitionAnimId = 0;

  if (displayedWallpaperChanged) {
    promotePendingWallpaper(instance);
  } else {
    discardPendingWallpaper(instance);
  }

  instance.transitionTime = 0.0F;
  instance.transitioning = false;
  instance.transitionDirection = WallpaperTransitionDirection::Forward;
  updateRendererState(instance);
  instance.surface->requestRedraw();

  if (displayedWallpaperChanged) {
    m_changed.emit();
  }

  runQueuedWallpaper(instance);
}

void Wallpaper::promotePendingWallpaper(WallpaperInstance& instance) {
  instance.currentSourceKind = std::exchange(instance.nextSourceKind, WallpaperSourceKind::Image);
  instance.currentImage = std::move(instance.nextImage);
  instance.currentColor = std::exchange(instance.nextColor, defaultWallpaperColor());
  instance.currentPath = std::exchange(instance.pendingPath, std::string{});
}

void Wallpaper::discardPendingWallpaper(WallpaperInstance& instance) {
  instance.nextImage.reset();
  instance.nextSourceKind = WallpaperSourceKind::Image;
  instance.nextColor = defaultWallpaperColor();
  instance.pendingPath.clear();
}

void Wallpaper::updateRendererState(WallpaperInstance& instance) {
  auto* wallpaperNode = instance.wallpaperNode;
  const auto& wpConfig = m_config.config().wallpaper;
  WaylandOutput output;
  output.connectorName = instance.connectorName;
  output.description = instance.description;
  const Color fillColor = resolveWallpaperFillColor(wpConfig, output);

  instance.fillNode->setStyle(
      RoundedRectStyle{
          .fill = fillColor,
          .fillMode = FillMode::Solid,
      }
  );
  const TextureHandle currentTexture = instance.currentImage.texture();
  const TextureHandle nextTexture = instance.nextImage.texture();
  const auto coversOpaquely = [&wpConfig](WallpaperSourceKind kind, const Color& color, const TextureHandle& texture) {
    if (kind == WallpaperSourceKind::Color) {
      return color.a >= 1.0F;
    }
    // Center and Fit leave the surface outside the image to the fill; the other modes cover all of it.
    const bool fillsSurface =
        wpConfig.fillMode != WallpaperFillMode::Center && wpConfig.fillMode != WallpaperFillMode::Fit;
    return fillsSurface && texture.opaque;
  };
  // The fill spans the whole surface beneath every source, so either it or every source drawn now must be opaque.
  const bool sourcesOpaque = coversOpaquely(instance.currentSourceKind, instance.currentColor, currentTexture)
      && (!instance.transitioning || coversOpaquely(instance.nextSourceKind, instance.nextColor, nextTexture));
  instance.surface->setOpaque(fillColor.a >= 1.0F || sourcesOpaque);
  wallpaperNode->setSources(
      instance.currentSourceKind, currentTexture.id, instance.currentColor, instance.nextSourceKind, nextTexture.id,
      instance.nextColor, static_cast<float>(currentTexture.width), static_cast<float>(currentTexture.height),
      static_cast<float>(nextTexture.width), static_cast<float>(nextTexture.height)
  );
  wallpaperNode->setTransition(
      instance.activeTransition, transitionProgressForTime(instance.transitionTime), instance.transitionParams
  );
  wallpaperNode->setFillMode(wpConfig.fillMode);
  wallpaperNode->setFillColor(fillColor);

  if (wpConfig.fillMode == WallpaperFillMode::Span) {
    wallpaperNode->setSpan(computeWallpaperSpanParams(m_wayland.outputs(), instance.outputName));
  } else {
    wallpaperNode->setSpan(WallpaperSpanParams{});
  }
}
