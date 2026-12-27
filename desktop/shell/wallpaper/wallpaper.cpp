#include "shell/wallpaper/wallpaper.h"

#include "config/config_service.h"
#include "core/log.h"
#include "cursor-shape-v1-client-protocol.h"
#include "shell/wallpaper/wallpaper_geometry.h"
#include "shell/wallpaper/wallpaper_paths.h"
#include "ui/palette.h"
#include "util/file_utils.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

  std::optional<std::string> resolveWallpaperPath(std::string_view path, std::optional<std::string_view> callerCwd) {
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

  constexpr Logger kLog("wallpaper");

} // namespace

Wallpaper::Wallpaper(
    WaylandConnection& wayland, ConfigService& config, RenderContext& renderContext, SharedTextureCache& textureCache,
    const pollen::desktop::theme::ThemeService& themeService
)
    : m_wayland(wayland), m_config(config), m_renderContext(renderContext), m_textureCache(textureCache),
      m_rotation(config, themeService, [this] { return shownOutputs(); }) {}

Wallpaper::Preview Wallpaper::preview(wl_output* output) const {
  for (const auto& surface : m_surfaces) {
    if (output == nullptr || surface->output() == output) {
      return surface->preview();
    }
  }
  return {};
}

void Wallpaper::holdUntilReady(wl_output* output, Surface& foreground) {
  for (const auto& surface : m_surfaces) {
    if (surface->output() == output) {
      surface->holdUntilReady(foreground);
      return;
    }
  }
}

bool Wallpaper::changeInProgress() const {
  return std::ranges::any_of(m_surfaces, [](const auto& surface) { return surface->changeInProgress(); });
}

bool Wallpaper::onPointerEvent(const PointerEvent& event) {
  wl_surface* eventSurface = event.surface;
  if (eventSurface == nullptr) {
    eventSurface = m_wayland.lastPointerSurface();
  }
  const bool onWallpaper = eventSurface != nullptr
      && std::ranges::any_of(m_surfaces, [&](const auto& surface) { return surface->ownsSurface(eventSurface); });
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
  // The texture cache re-uploads leased images after a reset; the surfaces apply them as they land.
  for (auto& surface : m_surfaces) {
    surface->refresh();
  }
}

void Wallpaper::preload() {
  const auto& config = m_config.config().wallpaper;
  if (!config.enabled || config.automation.enabled) {
    return;
  }
  const auto& outputs = m_wayland.outputs();
  for (const auto& output : outputs) {
    if (!output.done
        || output.connectorName.empty()
        || !output.hasUsableGeometry()
        || !wallpaper::outputEnabled(config, output)
        || m_externallyManagedOutputs.contains(output.connectorName)) {
      continue;
    }
    const auto path = m_config.wallpaper().pathFor(output.connectorName);
    if (path.empty() || path.starts_with("color:")) {
      continue;
    }
    m_textureCache.preload({.path = path, .coverage = wallpaperTextureCoverage(outputs, output.name, config.fillMode)});
  }
}

void Wallpaper::initialize() {
  // Register reload callback unconditionally so toggling enabled in config works.
  m_config.addReloadCallback([this] { reload(); }, "wallpaper");
  m_paletteConn = paletteChanged().connect([this] {
    for (auto& surface : m_surfaces) {
      surface->refresh();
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
        && wallpaper::outputEnabled(m_lastWallpaperConfig, output)) {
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
  shown.reserve(m_surfaces.size());
  const auto& outputs = m_wayland.outputs();
  for (const auto& surface : m_surfaces) {
    if (const auto output = std::ranges::find(outputs, surface->outputName(), &WaylandOutput::name);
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
    m_surfaces.clear();
    return;
  }

  // Wallpaper remains (or becomes) enabled, sync surfaces without teardown
  // to avoid flickering. syncSurfaces handles monitor override changes
  // (adds/removes surfaces) without disturbing existing ones.
  syncSurfaces();

  // Refresh renderer state on all surfaces to pick up fill mode / smoothness
  // changes that take effect immediately without a texture reload.
  for (auto& surface : m_surfaces) {
    surface->refreshTextureCoverage();
    surface->refresh();
  }
}

void Wallpaper::onOutputChange() {
  if (!m_wallpaperEnabled) {
    return;
  }
  syncSurfaces();
  for (auto& surface : m_surfaces) {
    surface->refreshTextureCoverage();
  }

  // Span fill mode maps a single image across the whole desktop, so a geometry
  // change on any output shifts the slice shown on every other output. Refresh
  // all surfaces; the node setters no-op when the span geometry is unchanged.
  if (m_config.config().wallpaper.fillMode == WallpaperFillMode::Span) {
    for (auto& surface : m_surfaces) {
      surface->refresh();
    }
  }
}

std::vector<WallpaperChange> Wallpaper::onStateChange() {
  kLog.info("state file changed, checking for updates");

  m_effectPicker.beginChange();

  std::vector<WallpaperChange> changes = std::exchange(m_pendingStartupChanges, {});
  for (auto& surface : m_surfaces) {
    std::string path = m_config.wallpaper().pathFor(surface->connectorName());
    if (surface->show(path)) {
      changes.push_back({.path = std::move(path), .connector = surface->connectorName()});
    }
  }

  // Any wallpaper change (manual selection, IPC, or automation) restarts the
  // rotation interval so the next automatic switch is a full interval away.
  if (!changes.empty()) {
    m_rotation.restartInterval();
  }
  return changes;
}

bool Wallpaper::applyWallpaperImage(
    const std::optional<std::string>& connector, std::string_view path, std::optional<std::string_view> callerCwd
) {
  std::vector<std::string> connectors;
  for (const auto& output : m_wayland.outputs()) {
    if (!output.connectorName.empty()) {
      connectors.push_back(output.connectorName);
    }
  }
  if (connector && !std::ranges::contains(connectors, *connector)) {
    return false;
  }
  const auto resolved = resolveWallpaperPath(path, callerCwd);
  if (!resolved) {
    return false;
  }
  // Per-output paths take precedence over the default, so an all-output switch must update both.
  m_config.setWallpaperPath(connector, *resolved, connector ? std::vector<std::string>{} : connectors);
  return true;
}

void Wallpaper::syncSurfaces() {
  const auto& outputs = m_wayland.outputs();

  // Remove surfaces of outputs that no longer exist or are now disabled by monitor override
  std::erase_if(m_surfaces, [&](const auto& surface) {
    const auto* output = [&] -> const WaylandOutput* {
      for (const auto& out : outputs) {
        if (out.name == surface->outputName()) {
          return &out;
        }
      }
      return nullptr;
    }();

    if (output == nullptr) {
      kLog.info("removing instance for output {} (disconnected)", surface->outputName());
      return true;
    }
    if (!output->done || !output->hasUsableGeometry()) {
      kLog.info("removing instance for output {} (geometry unavailable)", surface->outputName());
      return true;
    }

    // Check if a monitor override now disables this output
    if (!wallpaper::outputEnabled(m_config.config().wallpaper, *output)) {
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

  // Create surfaces for new outputs
  for (const auto& output : outputs) {
    if (!output.done || output.connectorName.empty() || !output.hasUsableGeometry()) {
      continue;
    }

    bool exists = std::ranges::any_of(m_surfaces, [&output](const auto& surface) {
      return surface->outputName() == output.name;
    });
    if (exists) {
      continue;
    }

    if (!wallpaper::outputEnabled(m_config.config().wallpaper, output)) {
      kLog.info("skipping {} ({}): disabled by monitor override", output.connectorName, output.description);
      continue;
    }
    if (m_externallyManagedOutputs.contains(output.connectorName)) {
      kLog.info("skipping {} ({}): managed by external source", output.connectorName, output.description);
      continue;
    }

    createSurface(output);
  }
}

void Wallpaper::setOutputExternallyManaged(const std::string& connector, bool managed) {
  if (connector.empty()) {
    return;
  }
  const bool changed =
      managed ? m_externallyManagedOutputs.insert(connector).second : (m_externallyManagedOutputs.erase(connector) > 0);
  if (changed && m_wallpaperEnabled) {
    syncSurfaces();
  }
}

void Wallpaper::createSurface(const WaylandOutput& output) {
  kLog.info(
      "creating on {} ({}), path={}", output.connectorName, output.description,
      m_config.wallpaper().pathFor(output.connectorName)
  );
  auto surface = std::make_unique<WallpaperSurface>(
      output, m_wayland, m_config, m_renderContext, m_textureCache, m_effectPicker, m_changed
  );
  if (!surface->initialize()) {
    kLog.warn("failed to initialize surface for output {}", output.name);
    return;
  }
  m_surfaces.push_back(std::move(surface));
}
