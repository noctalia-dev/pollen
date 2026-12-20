#include "capture/screenshot_service.h"

#include "capture/region_selection.h"
#include "capture/screenshot_compose.h"
#include "capture/screenshot_delivery.h"
#include "capture/screenshot_geometry.h"
#include "capture/screenshot_region_overlay.h"
#include "capture/screenshot_state.h"
#include "capture/screenshot_targets.h"
#include "config/config_service.h"
#include "config/config_types.h"
#include "core/deferred_call.h"
#include "core/input/key_chord.h"
#include "core/input/key_modifiers.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "notification/notification_manager.h"
#include "pipewire/sound_player.h"
#include "render/codecs/image_encoder.h"
#include "render/core/image_decoder.h"
#include "render/core/image_resize.h"
#include "render/render_context.h"
#include "shell/panel/panel_manager.h"
#include "shell/wayland/clipboard_service.h"
#include "shell/wayland/foreign_toplevels.h"
#include "time/time_format.h"
#include "umbriel/compositor_platform.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <gio/gio.h>
#include <sstream>
#include <unistd.h>
#include <utility>

namespace {

  constexpr Logger kLog("screenshot");

  // Decoded file pixels stand in for a capture: straight RGBA, no cursor variant.
  [[nodiscard]] std::expected<capture::ScreenshotImage, std::string> loadImageForAnnotation(const std::string& path) {
    auto loaded = loadImageFile(path);
    if (!loaded) {
      return std::unexpected(loaded.error());
    }
    if (loaded->width <= 0 || loaded->height <= 0) {
      return std::unexpected("image has no pixels");
    }
    return capture::ScreenshotImage{
        .image = ScreencopyImage{.width = loaded->width, .height = loaded->height, .rgba = std::move(loaded->rgba)},
        .cursorStatus = capture::CursorToggleStatus::NotCaptured,
    };
  }

} // namespace

struct ScreenshotService::CaptureBatch {
  enum class Kind : std::uint8_t { Freeze, Desktop, Region };

  Kind kind;
  capture::ScreenshotOutputOptions options;
  LogicalRect globalRegion{};
  std::unique_ptr<ScreenshotCaptureBatch> capture;
};

ScreenshotService::ScreenshotService(
    WaylandConnection& wayland, CompositorPlatform& platform, ConfigService& configService,
    NotificationManager& notifications, ClipboardService* clipboard
)
    : m_wayland(wayland), m_platform(platform), m_notifications(notifications), m_configService(configService),
      m_clipboard(clipboard), m_capture(wayland), m_toplevelCapture(wayland),
      m_delivery(
          notifications, configService, clipboard,
          [this](const std::filesystem::path& path) { annotateSavedScreenshot(path); }
      ),
      m_annotation(
          wayland, configService, m_delivery,
          {
              .freeze = [this] { freezeForAnnotation(); },
              .captureRegion =
                  [this](capture::ScreenshotOutputOptions options) { captureRegionFromAnnotation(std::move(options)); },
              .captureWindow =
                  [this](capture::ScreenshotOutputOptions options) { captureWindowFromAnnotation(std::move(options)); },
              .defaultOptions = [this] { return m_regionOutputOptions; },
          }
      ),
      m_regionSelection(
          wayland, configService,
          {
              .failed =
                  [this](const std::string& message) {
                    m_frozenScreenshots.clear();
                    notifyError(message);
                  },
              .cancelled = [this] { m_frozenScreenshots.clear(); },
              .outputPicked = [this](
                                  wl_output* output, const capture::ScreenshotOutputOptions& options,
                                  std::optional<std::vector<capture::FrozenScreenshot>> frozen
                              ) { onOutputPicked(output, options, std::move(frozen)); },
              .regionPicked = [this](
                                  LogicalRect region, const capture::ScreenshotOutputOptions& options,
                                  std::optional<std::vector<capture::FrozenScreenshot>> frozen
                              ) { onRegionPicked(region, options, std::move(frozen)); },
          }
      ) {}

ScreenshotService::~ScreenshotService() = default;

bool ScreenshotService::available() const noexcept { return m_capture.available(); }

void ScreenshotService::onOutputChange() {
  if (m_regionSelection.overlay() != nullptr) {
    m_regionSelection.overlay()->onOutputChange();
  }
  if (m_annotation.overlay() != nullptr) {
    m_annotation.overlay()->onOutputChange();
  }
  if (m_colorPickerOverlay != nullptr) {
    m_colorPickerOverlay->onOutputChange();
  }
}

bool ScreenshotService::onPointerEvent(const PointerEvent& event) {
  if (m_annotation.overlay() != nullptr && m_annotation.overlay()->isActive()) {
    return m_annotation.overlay()->onPointerEvent(event);
  }
  if (m_colorPickerOverlay != nullptr && m_colorPickerOverlay->isActive()) {
    return m_colorPickerOverlay->onPointerEvent(event);
  }
  if (m_regionSelection.overlay() == nullptr || !m_regionSelection.overlay()->isActive()) {
    return false;
  }
  return m_regionSelection.overlay()->onPointerEvent(event);
}

bool ScreenshotService::onKeyboardEvent(const KeyboardEvent& event) {
  // While a capture is up, every press is the capture's: a compositor without a focus grab (niri)
  // leaves the keyboard on an older exclusive panel such as the launcher, and a press that fell
  // through from here would land in that panel's search field or launch its selected app (#4641).
  if (m_annotation.overlay() != nullptr && m_annotation.overlay()->isActive()) {
    return m_annotation.overlay()->onKeyboardEvent(event) || event.pressed;
  }
  if (m_colorPickerOverlay != nullptr && m_colorPickerOverlay->isActive()) {
    if (event.pressed) {
      m_colorPickerOverlay->onKeyboardEvent(event);
    }
    return event.pressed;
  }

  const bool regionActive = m_regionSelection.overlay() != nullptr && m_regionSelection.overlay()->isActive();
  if (!event.pressed) {
    // The region overlay tracks the release of a held Space modifier.
    return regionActive && m_regionSelection.overlay()->onKeyRelease(event);
  }
  if (!m_freezeCaptureActive && !regionActive) {
    return false;
  }
  if (regionActive) {
    m_regionSelection.overlay()->onKeyboardEvent(event);
    return true;
  }
  if (KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
    cancelRegionCapture();
  }
  return true;
}

void ScreenshotService::onModifiersChanged() {
  if (m_regionSelection.overlay() != nullptr && m_regionSelection.overlay()->isActive()) {
    m_regionSelection.overlay()->onModifiersChanged();
  }
}

bool ScreenshotService::overlayBusy() const noexcept {
  return (m_regionSelection.overlay() != nullptr && m_regionSelection.overlay()->isActive())
      || (m_annotation.overlay() != nullptr && m_annotation.overlay()->isActive())
      || (m_colorPickerOverlay != nullptr && m_colorPickerOverlay->isActive())
      || m_nativeCapture.has_value()
      || m_freezeCaptureActive;
}

bool ScreenshotService::readyToCapture(const capture::ScreenshotOutputOptions& options, bool annotateIsOutput) {
  if (!available()) {
    notifyError("Screen capture is not available on this compositor");
    return false;
  }
  if (!(annotateIsOutput && options.annotate) && !capture::hasAnyOutput(options)) {
    notifyError("No screenshot output enabled");
    return false;
  }
  return true;
}

bool ScreenshotService::captureBusy() const noexcept { return overlayBusy() || m_capture.busy() || m_captureBatch; }

bool ScreenshotService::requestNativeCapture(
    UmbrielScreenshots::Kind kind, const capture::ScreenshotOutputOptions& options, const std::string& connector
) {
  auto& native = m_wayland.extension<UmbrielScreenshots>();
  if ((kind == UmbrielScreenshots::Kind::Region && options.rememberLastRegion)
      || !native.request(kind, connector, options.confirmRegion, options.freezeScreen)) {
    return false;
  }
  m_nativeCapture = options;
  return true;
}

void ScreenshotService::bindNativeScreenshots() {
  // IPC overrides apply to a single request. Only the saved preference
  // should affect later compositor shortcuts.
  auto syncFreezeScreen = [this, alive = std::weak_ptr(m_lifetime)] {
    if (!alive.expired()) {
      m_wayland.extension<UmbrielScreenshots>().setFreezeScreen(m_configService.config().shell.screenshot.freezeScreen);
    }
  };
  syncFreezeScreen();
  m_configService.addReloadCallback(syncFreezeScreen, "screenshot");
  m_wayland.extension<UmbrielScreenshots>().setCompletion([this, alive = std::weak_ptr(m_lifetime)](
                                                              UmbrielScreenshots::Result result,
                                                              UmbrielScreenshots::Kind kind, bool requested,
                                                              UmbrielScreenshots::Frame frame
                                                          ) {
    if (!alive.expired()) {
      finishNativeCapture(result, kind, requested, std::move(frame));
    }
  });
}

std::expected<void, std::string>
ScreenshotService::captureFullscreenTarget(std::string_view token, const capture::ScreenshotOutputOptions& options) {
  if (token == "all" || token == "*") {
    captureAllOutputs(options);
    return {};
  }
  if (token == "pick") {
    const auto outputs = capture::validOutputs(m_wayland);
    if (outputs.size() <= 1) {
      captureFullscreen(options, outputs.empty() ? nullptr : outputs.front());
      return {};
    }
    auto* renderContext = PanelManager::instance().renderContext();
    if (renderContext == nullptr) {
      return std::unexpected("render context unavailable");
    }
    beginFullscreenCapture(*renderContext, options);
    return {};
  }
  if (!token.empty()) {
    auto output = capture::resolveOutputSelector(m_wayland, token);
    if (!output) {
      return std::unexpected(std::move(output).error());
    }
    captureFullscreen(options, *output);
    return {};
  }
  captureFullscreen(options);
  return {};
}

std::expected<void, std::string>
ScreenshotService::captureFocusedWindow(const capture::ScreenshotOutputOptions& options) {
  if (!m_toplevelCapture.available() && !m_wayland.extension<UmbrielScreenshots>().enabled()) {
    return std::unexpected("window capture is not available on this compositor");
  }
  if (overlayBusy()) {
    return std::unexpected("a screenshot overlay is already active");
  }
  if (m_toplevelCapture.busy()) {
    return std::unexpected("a window capture is already in progress");
  }
  if (!options.annotate && !capture::hasAnyOutput(options)) {
    return std::unexpected("no screenshot output enabled");
  }
  if (requestNativeCapture(UmbrielScreenshots::Kind::Window, options)) {
    rememberAnnotationCaptureTarget();
    return {};
  }
  auto target = capture::resolveFocusedWindow(m_platform, m_wayland);
  if (!target.has_value()) {
    return std::unexpected(std::move(target).error());
  }
  rememberAnnotationCaptureTarget();
  captureWindow(*target, options);
  return {};
}

void ScreenshotService::finishNativeCapture(
    UmbrielScreenshots::Result result, UmbrielScreenshots::Kind kind, bool requested, UmbrielScreenshots::Frame frame
) {
  auto options = requested ? std::exchange(m_nativeCapture, std::nullopt)
                           : std::optional(capture::screenshotOutputOptions(m_configService.config()));
  if (!options || result == UmbrielScreenshots::Result::Cancelled) {
    return;
  }
  if (result == UmbrielScreenshots::Result::Failed) {
    notifyError("Screenshot failed");
    return;
  }
  if (!requested) {
    if (overlayBusy()) {
      notifyError("A screenshot overlay is already active");
      return;
    }
    rememberAnnotationCaptureTarget();
  }
  if (!options->annotate && !capture::hasAnyOutput(*options)) {
    notifyError("No screenshot output enabled");
    return;
  }
  playCaptureSound();
  const auto path = capture::needsScreenshotPath(*options)
      ? std::optional(makeScreenshotPath(*options, UmbrielScreenshots::fileLabel(kind)))
      : std::nullopt;
  auto image = capture::screenshotFromNativeFrame(std::move(frame), options->showCursor, options->annotate);
  deliverCaptureResult(std::move(image), *options, path);
}

void ScreenshotService::rememberAnnotationCaptureTarget() { m_annotationWindow.remember(m_platform, m_wayland); }

void ScreenshotService::captureWindow(
    ext_foreign_toplevel_handle_v1* handle, const capture::ScreenshotOutputOptions& options
) {
  const std::optional<std::filesystem::path> destPath =
      capture::needsScreenshotPath(options) ? std::optional(makeScreenshotPath(options, "window")) : std::nullopt;
  m_toplevelCapture.capture(
      handle, 0, 0, [this, options, destPath](std::optional<ScreencopyImage> image, std::string error) {
        if (error.empty() && image.has_value()) {
          playCaptureSound();
          deliverCaptureResult(
              capture::ScreenshotImage{
                  .image = std::move(*image),
                  .cursorVisible = false,
                  .cursorStatus = capture::CursorToggleStatus::NotCaptured,
              },
              options, destPath
          );
          return;
        }
        kLog.warn("window screenshot failed: {}", error);
        notifyError(error.empty() ? "Screenshot failed" : error);
      }
  );
}

wl_output* ScreenshotService::preferredCaptureOutput() const {
  if (wl_output* output = m_platform.preferredInteractiveOutput(); output != nullptr) {
    return output;
  }
  const auto outputs = capture::validOutputs(m_wayland);
  return outputs.empty() ? nullptr : outputs.front();
}

void ScreenshotService::captureFullscreen(const capture::ScreenshotOutputOptions& options, wl_output* output) {
  // Repeated shortcuts must not cancel or queue behind the current capture.
  if (captureBusy()) {
    return;
  }
  if (!readyToCapture(options, false)) {
    return;
  }
  if (output == nullptr) {
    output = preferredCaptureOutput();
  }
  if (output == nullptr) {
    notifyError("No outputs available");
    return;
  }
  rememberAnnotationCaptureTarget();
  if (const auto* out = m_wayland.findOutputByWl(output); out
      && !out->connectorName.empty()
      && requestNativeCapture(UmbrielScreenshots::Kind::Output, options, out->connectorName)) {
    return;
  }
  playCaptureSound();
  captureOutput(output, std::nullopt, "screenshot", options);
}

void ScreenshotService::captureFullscreenInteractive(
    RenderContext& renderContext, const capture::ScreenshotOutputOptions& options
) {
  if (!readyToCapture(options, false)) {
    return;
  }
  if (capture::validOutputs(m_wayland).size() <= 1) {
    captureFullscreen(options);
    return;
  }
  beginFullscreenCapture(renderContext, options);
}

void ScreenshotService::beginRegionCapture(
    RenderContext& renderContext, const capture::ScreenshotOutputOptions& options, bool rememberTarget
) {
  // Repeated shortcuts must not cancel or queue behind the current capture.
  if (captureBusy()) {
    return;
  }
  if (!readyToCapture(options, true)) {
    return;
  }

  m_regionOutputOptions = options;
  m_regionRenderContext = &renderContext;
  m_regionFullscreenPick = false;
  if (rememberTarget) {
    rememberAnnotationCaptureTarget();
  }

  if (requestNativeCapture(UmbrielScreenshots::Kind::Region, options)) {
    return;
  }
  if (options.freezeScreen) {
    scheduleFreezeCapture();
    return;
  }

  m_regionSelection.begin(renderContext, options, false, {});
}

void ScreenshotService::beginFullscreenCapture(
    RenderContext& renderContext, const capture::ScreenshotOutputOptions& options
) {
  // Repeated shortcuts must not cancel or queue behind the current capture.
  if (captureBusy()) {
    return;
  }
  if (!readyToCapture(options, false)) {
    return;
  }

  m_regionOutputOptions = options;
  m_regionRenderContext = &renderContext;
  m_regionFullscreenPick = true;
  rememberAnnotationCaptureTarget();

  if (options.freezeScreen) {
    scheduleFreezeCapture();
    return;
  }

  m_regionSelection.begin(renderContext, options, true, {});
}

void ScreenshotService::scheduleFreezeCapture() {
  // Marking the freeze active up front makes overlayBusy() reject repeats until it starts.
  m_freezeCaptureActive = true;
  DeferredCall::callLater([this, alive = std::weak_ptr(m_lifetime)] {
    if (!alive.expired() && m_freezeCaptureActive && !m_captureBatch) {
      beginFreezeCapture();
    }
  });
}

void ScreenshotService::beginFreezeCapture() {
  if (m_regionRenderContext == nullptr) {
    m_freezeCaptureActive = false;
    notifyError("Render context unavailable");
    return;
  }

  m_frozenScreenshots.clear();
  auto frames = ScreenshotCaptureBatch::framesFor(capture::validOutputs(m_wayland));
  if (frames.empty()) {
    m_freezeCaptureActive = false;
    notifyError("No outputs available");
    return;
  }

  m_freezeCaptureActive = true;
  startCaptureBatch({.kind = CaptureBatch::Kind::Freeze, .options = m_regionOutputOptions}, std::move(frames));
}

void ScreenshotService::startCaptureBatch(CaptureBatch batch, std::vector<ScreenshotCaptureBatch::Frame> frames) {
  const bool retainCursor = batch.options.annotate
      || (batch.kind == CaptureBatch::Kind::Freeze && m_freezeTarget == FreezeTarget::Annotation);
  const bool showCursor = batch.options.showCursor;
  m_captureBatch = std::make_unique<CaptureBatch>(std::move(batch));
  m_captureBatch->capture = std::make_unique<ScreenshotCaptureBatch>(
      m_wayland, std::move(frames), showCursor, retainCursor,
      [this](std::vector<ScreenshotCaptureBatch::Frame> done) { finishCaptureBatch(std::move(done)); }
  );
}

void ScreenshotService::finishCaptureBatch(std::vector<ScreenshotCaptureBatch::Frame> results) {
  auto batch = std::move(m_captureBatch);
  if (batch->kind == CaptureBatch::Kind::Freeze) {
    for (auto& frame : results) {
      if (!frame.image || !frame.error.empty()) {
        kLog.warn("failed to freeze output: {}", frame.error.empty() ? "empty frame" : frame.error);
      } else if (m_wayland.findOutputByWl(frame.output) != nullptr) {
        m_frozenScreenshots.push_back({.output = frame.output, .image = std::move(*frame.image)});
      }
    }
    finishFreezeCapture();
    return;
  }

  const bool region = batch->kind == CaptureBatch::Kind::Region;
  std::vector<capture::GlobalRegionPiece> pieces;
  std::vector<capture::CapturedOutputFrame> frames;
  for (auto& frame : results) {
    if (!frame.image || !frame.error.empty()) {
      kLog.warn("screenshot failed: {}", frame.error.empty() ? "empty frame" : frame.error);
      notifyError(frame.error.empty() ? "Screenshot failed" : frame.error);
      return;
    }
    const auto* out = m_wayland.findOutputByWl(frame.output);
    if (out == nullptr) {
      notifyError("Failed to combine screenshots");
      return;
    }
    if (region) {
      pieces.push_back({.output = out, .localRegion = *frame.region, .image = std::move(*frame.image)});
    } else {
      frames.push_back({.image = std::move(*frame.image), .output = out});
    }
  }

  auto image = region ? capture::composeGlobalRegion(batch->globalRegion, std::move(pieces))
                      : capture::stitchOutputFrames(std::move(frames));
  if (!image) {
    notifyError("Failed to combine screenshots");
    return;
  }
  const auto& options = batch->options;
  const auto destPath = capture::needsScreenshotPath(options)
      ? std::optional(makeScreenshotPath(options, region ? "region" : "desktop"))
      : std::nullopt;
  deliverCaptureResult(std::move(*image), options, destPath);
}

void ScreenshotService::finishFreezeCapture() {
  m_freezeCaptureActive = false;
  const FreezeTarget target = std::exchange(m_freezeTarget, FreezeTarget::Region);

  if (m_regionRenderContext == nullptr) {
    notifyError("Render context unavailable");
    m_frozenScreenshots.clear();
    return;
  }

  if (target == FreezeTarget::Annotation) {
    if (m_frozenScreenshots.empty()) {
      notifyError("Failed to freeze the screen");
      m_annotation.resumeAfterFailedFreeze();
      return;
    }
    (void)ensureAnnotationOverlay();
    m_annotation.applyFrozen(std::move(m_frozenScreenshots));
    m_frozenScreenshots.clear();
    return;
  }

  if (target == FreezeTarget::ColorPicker) {
    if (m_frozenScreenshots.empty()) {
      notifyError("Failed to freeze screen");
      return;
    }
    ensureColorPickerOverlay();
    m_colorPickerOverlay->begin(std::move(m_frozenScreenshots), preferredCaptureOutput());
    m_frozenScreenshots.clear();
    return;
  }

  if (m_frozenScreenshots.empty()) {
    notifyError("Failed to freeze screen");
    return;
  }

  m_regionSelection.begin(
      *m_regionRenderContext, m_regionOutputOptions, m_regionFullscreenPick, std::exchange(m_frozenScreenshots, {})
  );
}

void ScreenshotService::abortFreezeCapture(const std::string& message) {
  m_captureBatch.reset();
  m_freezeCaptureActive = false;
  m_freezeTarget = FreezeTarget::Region;
  m_frozenScreenshots.clear();
  if (!message.empty()) {
    notifyError(message);
  }
}

void ScreenshotService::cancelRegionCapture() {
  if (m_freezeCaptureActive) {
    abortFreezeCapture({});
    return;
  }
  m_regionSelection.cancel();
}

void ScreenshotService::beginAnnotation(
    RenderContext& renderContext, const capture::ScreenshotOutputOptions& options, bool freezeFirst
) {
  if (captureBusy()) {
    return;
  }
  m_regionRenderContext = &renderContext;
  m_regionOutputOptions = options;
  m_regionFullscreenPick = false;
  if (!ensureAnnotationOverlay()) {
    notifyError("Render context unavailable");
    return;
  }
  rememberAnnotationCaptureTarget();
  m_annotation.prepareLive(options);

  if (freezeFirst) {
    m_freezeTarget = FreezeTarget::Annotation;
    scheduleFreezeCapture();
    return;
  }

  m_annotation.beginLive();
}

void ScreenshotService::beginColorPick(RenderContext& renderContext) {
  if (!available()) {
    notifyError("Screen capture is not available on this compositor");
    return;
  }
  if (captureBusy()) {
    return;
  }
  m_regionRenderContext = &renderContext;
  // Defaults: no cursor in the frozen frames, no annotation cursor retention.
  m_regionOutputOptions = capture::ScreenshotOutputOptions{};
  m_regionFullscreenPick = false;
  m_freezeTarget = FreezeTarget::ColorPicker;
  scheduleFreezeCapture();
}

void ScreenshotService::ensureColorPickerOverlay() {
  if (m_colorPickerOverlay == nullptr) {
    m_colorPickerOverlay = std::make_unique<capture::ColorPickerOverlay>();
  }
  m_colorPickerOverlay->initialize(m_wayland, m_regionRenderContext);
  const auto& keybinds = m_configService.config().keybinds;
  m_colorPickerOverlay->setKeybindLabels({
      .pick = primaryKeybindLabel(keybinds.validate, KeybindAction::Validate),
      .move = std::format(
          "{} {} {} {}", primaryKeybindLabel(keybinds.left, KeybindAction::Left),
          primaryKeybindLabel(keybinds.up, KeybindAction::Up), primaryKeybindLabel(keybinds.down, KeybindAction::Down),
          primaryKeybindLabel(keybinds.right, KeybindAction::Right)
      ),
      .cancel = primaryKeybindLabel(keybinds.cancel, KeybindAction::Cancel),
  });
  m_colorPickerOverlay->setFailureCallback([this](const std::string& message) { notifyError(message); });
  m_colorPickerOverlay->setPickCallback([this](std::optional<capture::PickedColor> color) {
    if (color.has_value()) {
      m_delivery.deliverColor(*color);
    }
  });
}

std::expected<void, std::string> ScreenshotService::beginImageFileAnnotation(
    RenderContext& renderContext, const std::string& path, const capture::ScreenshotOutputOptions& options
) {
  if (preferredCaptureOutput() == nullptr) {
    return std::unexpected("no usable output for the annotation editor");
  }
  auto image = loadImageForAnnotation(path);
  if (!image) {
    return std::unexpected(image.error());
  }

  m_regionRenderContext = &renderContext;
  m_regionOutputOptions = options;
  m_regionFullscreenPick = false;
  m_frozenScreenshots.clear();

  // Done writes a new screenshot file rather than overwriting the source image.
  const std::optional<std::filesystem::path> destPath =
      capture::needsScreenshotPath(options) ? std::optional(makeScreenshotPath(options, "annotated")) : std::nullopt;
  rememberAnnotationCaptureTarget();
  beginImageAnnotation(std::move(*image), options, destPath);
  return {};
}

void ScreenshotService::deliverFrozenGlobalRegion(
    LogicalRect globalRegion, const capture::ScreenshotOutputOptions& options
) {
  auto composed = capture::cropFrozenGlobalRegion(m_wayland, m_frozenScreenshots, globalRegion);
  m_frozenScreenshots.clear();
  if (!composed.has_value()) {
    notifyError("Failed to crop frozen screenshot");
    return;
  }
  const std::optional<std::filesystem::path> destPath =
      capture::needsScreenshotPath(options) ? std::optional(makeScreenshotPath(options, "region")) : std::nullopt;
  deliverCaptureResult(std::move(*composed), options, destPath);
}

void ScreenshotService::captureGlobalRegion(LogicalRect globalRegion, const capture::ScreenshotOutputOptions& options) {
  const auto targets = capture::intersectGlobalRegion(m_wayland, globalRegion);
  if (targets.empty()) {
    notifyError("No outputs available");
    return;
  }
  if (targets.size() == 1) {
    captureOutput(targets.front().output, targets.front().localRegion, "region", options);
    return;
  }

  std::vector<ScreenshotCaptureBatch::Frame> frames;
  frames.reserve(targets.size());
  for (const auto& target : targets) {
    frames.push_back({.output = target.output, .region = target.localRegion});
  }
  startCaptureBatch(
      {.kind = CaptureBatch::Kind::Region, .options = options, .globalRegion = globalRegion}, std::move(frames)
  );
}

void ScreenshotService::deliverFrozenRegion(
    LogicalRect region, wl_output* output, const capture::ScreenshotOutputOptions& options
) {
  auto cropped = capture::cropFrozenRegion(m_wayland, m_frozenScreenshots, output, region);
  m_frozenScreenshots.clear();
  if (!cropped.has_value()) {
    notifyError("Failed to crop frozen screenshot");
    return;
  }
  const std::optional<std::filesystem::path> destPath =
      capture::needsScreenshotPath(options) ? std::optional(makeScreenshotPath(options, "region")) : std::nullopt;
  deliverCaptureResult(std::move(*cropped), options, destPath);
}

void ScreenshotService::completeFullscreenSelection(
    wl_output* output, const capture::ScreenshotOutputOptions& options
) {
  if (output == nullptr) {
    m_frozenScreenshots.clear();
    return;
  }
  if (options.freezeScreen && !m_frozenScreenshots.empty()) {
    const auto* out = m_wayland.findOutputByWl(output);
    if (out == nullptr) {
      notifyError("Failed to crop frozen screenshot");
      m_frozenScreenshots.clear();
      return;
    }
    deliverFrozenRegion(
        LogicalRect{
            .x = 0,
            .y = 0,
            .width = out->logicalWidth,
            .height = out->logicalHeight,
        },
        output, options
    );
    return;
  }
  m_frozenScreenshots.clear();
  captureOutput(output, std::nullopt, "screenshot", options);
}

void ScreenshotService::captureOutput(
    wl_output* output, std::optional<LogicalRect> region, const std::string& labelBase,
    const capture::ScreenshotOutputOptions& options, int pathSuffix
) {
  if (output == nullptr) {
    notifyError("No output for capture");
    return;
  }

  PendingCapture pending{
      .output = output,
      .region = region,
      .outputOptions = options,
      .labelBase = labelBase,
      .pathSuffix = pathSuffix,
  };
  if (m_capture.busy()) {
    m_captureQueue.push_back(std::move(pending));
    return;
  }
  startCapture(pending);
}

void ScreenshotService::startCapture(const PendingCapture& pending) {
  auto destPath = capture::needsScreenshotPath(pending.outputOptions)
      ? std::optional(makeScreenshotPath(pending.outputOptions, pending.labelBase, pending.pathSuffix))
      : std::nullopt;
  m_capture.capture(
      pending.output, pending.region, pending.outputOptions.showCursor, pending.outputOptions.annotate,
      [this, options = pending.outputOptions,
       destPath = std::move(destPath)](std::optional<capture::ScreenshotImage> image, const std::string& error) {
        onCaptureComplete(std::move(image), error, options, destPath);
      }
  );
}

void ScreenshotService::startNextQueuedCapture() {
  if (m_captureQueue.empty() || m_capture.busy()) {
    return;
  }
  DeferredCall::callLater([this] {
    if (m_captureQueue.empty() || m_capture.busy()) {
      return;
    }
    PendingCapture pending = std::move(m_captureQueue.front());
    m_captureQueue.erase(m_captureQueue.begin());
    startCapture(pending);
  });
}

void ScreenshotService::captureAllOutputs(const capture::ScreenshotOutputOptions& options) {
  if (captureBusy()) {
    return;
  }
  rememberAnnotationCaptureTarget();
  if (requestNativeCapture(UmbrielScreenshots::Kind::Desktop, options)) {
    return;
  }
  const auto outputs = capture::validOutputs(m_wayland);
  if (outputs.empty()) {
    notifyError("No outputs available");
    return;
  }
  playCaptureSound();
  if (outputs.size() == 1) {
    const auto* out = m_wayland.findOutputByWl(outputs.front());
    if (out == nullptr) {
      notifyError("No outputs available");
      return;
    }
    captureOutput(
        outputs.front(), std::nullopt, out->connectorName.empty() ? "monitor-1" : out->connectorName, options
    );
    return;
  }

  startCaptureBatch(
      {.kind = CaptureBatch::Kind::Desktop, .options = options}, ScreenshotCaptureBatch::framesFor(outputs)
  );
}

void ScreenshotService::deliverCaptureResult(
    capture::ScreenshotImage image, const capture::ScreenshotOutputOptions& options,
    std::optional<std::filesystem::path> destPath
) {
  if (options.annotate && image.image.width > 0 && image.image.height > 0) {
    beginImageAnnotation(std::move(image), options, std::move(destPath));
    return;
  }
  m_delivery.deliver(std::move(image.image), options, std::move(destPath));
}

void ScreenshotService::onCaptureComplete(
    std::optional<capture::ScreenshotImage> image, const std::string& error,
    const capture::ScreenshotOutputOptions& options, std::optional<std::filesystem::path> destPath
) {
  if (!error.empty() || !image.has_value()) {
    kLog.warn("screenshot failed: {}", error.empty() ? "empty frame" : error);
    notifyError(error.empty() ? "Screenshot failed" : error);
    startNextQueuedCapture();
    return;
  }

  deliverCaptureResult(std::move(*image), options, std::move(destPath));
  startNextQueuedCapture();
}

std::filesystem::path ScreenshotService::makeScreenshotPath(
    const capture::ScreenshotOutputOptions& options, const std::string& labelBase, int suffix
) const {
  // An open editor still holds the name its Done or Save will write to.
  return m_delivery.makePath(options, labelBase, suffix, m_annotation.heldPath());
}

bool ScreenshotService::ensureAnnotationOverlay() {
  if (m_regionRenderContext == nullptr) {
    m_regionRenderContext = PanelManager::instance().renderContext();
  }
  return m_annotation.ensure(m_regionRenderContext);
}

void ScreenshotService::beginImageAnnotation(
    capture::ScreenshotImage image, const capture::ScreenshotOutputOptions& options,
    std::optional<std::filesystem::path> destPath
) {
  if (!ensureAnnotationOverlay()) {
    kLog.warn("annotate requested but no render context is available; delivering unannotated");
    m_delivery.deliver(std::move(image.image), options, std::move(destPath));
    return;
  }
  m_annotation.beginImage(std::move(image), options, std::move(destPath), preferredCaptureOutput());
}

void ScreenshotService::freezeForAnnotation() {
  if (!available()) {
    notifyError("Screen capture is not available on this compositor");
    return;
  }
  // Surfaces go away before the first capture_output request, so the frame the
  // compositor copies no longer contains the ink.
  m_annotation.overlay()->hideForCapture();
  m_freezeTarget = FreezeTarget::Annotation;
  beginFreezeCapture();
}

void ScreenshotService::captureRegionFromAnnotation(capture::ScreenshotOutputOptions options) {
  if (!available()) {
    notifyError("Screen capture is not available on this compositor");
    return;
  }
  m_annotation.overlay()->cancel();
  // The editor held focus, so keep the target recorded before it opened.
  beginRegionCapture(*m_regionRenderContext, options, false);
}

void ScreenshotService::captureWindowFromAnnotation(capture::ScreenshotOutputOptions options) {
  if (!m_toplevelCapture.available()) {
    notifyError("Window capture is not available on this compositor");
    return;
  }
  if (m_toplevelCapture.busy()) {
    notifyError("A window capture is already in progress");
    return;
  }
  ext_foreign_toplevel_handle_v1* target = m_annotationWindow.live(m_platform);
  if (target == nullptr) {
    notifyError(m_annotationWindow.unavailableReason());
    return;
  }
  m_annotation.overlay()->cancel();
  captureWindow(target, options);
}

void ScreenshotService::onOutputPicked(
    wl_output* output, const capture::ScreenshotOutputOptions& options,
    std::optional<std::vector<capture::FrozenScreenshot>> frozen
) {
  m_regionFullscreenPick = false;
  if (frozen.has_value()) {
    m_frozenScreenshots = std::move(*frozen);
  }
  playCaptureSound();
  completeFullscreenSelection(output, options);
}

void ScreenshotService::onRegionPicked(
    LogicalRect region, const capture::ScreenshotOutputOptions& options,
    std::optional<std::vector<capture::FrozenScreenshot>> frozen
) {
  if (frozen.has_value()) {
    m_frozenScreenshots = std::move(*frozen);
  }
  playCaptureSound();
  if (options.freezeScreen && !m_frozenScreenshots.empty()) {
    deliverFrozenGlobalRegion(region, options);
    return;
  }
  captureGlobalRegion(region, options);
}

void ScreenshotService::annotateSavedScreenshot(const std::filesystem::path& path) {
  if (overlayBusy()) {
    notifyError("A screenshot overlay is already active");
    return;
  }
  auto* renderContext = PanelManager::instance().renderContext();
  if (renderContext == nullptr) {
    notifyError("Render context unavailable");
    return;
  }
  if (const auto started = beginImageFileAnnotation(
          *renderContext, path.string(), capture::screenshotOutputOptions(m_configService.config())
      );
      !started) {
    notifyError(started.error());
  }
}

void ScreenshotService::notifyError(const std::string& message) { m_delivery.notifyError(message); }

void ScreenshotService::setSoundPlayer(SoundPlayer* soundPlayer) { m_soundPlayer = soundPlayer; }

void ScreenshotService::playCaptureSound() {
  if (m_soundPlayer != nullptr) {
    m_soundPlayer->play(SoundPlayer::kEventScreenCapture);
  }
}
