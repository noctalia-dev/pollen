#include "capture/screenshot_service.h"

#include "capture/screenshot_state.h"
#include "capture/screenshot_targets.h"
#include "config/config_service.h"
#include "core/log.h"
#include "pipewire/sound_player.h"
#include "render/core/image_decoder.h"
#include "shell/panel/panel_manager.h"
#include "umbriel/compositor_platform.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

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

ScreenshotService::ScreenshotService(
    WaylandConnection& wayland, CompositorPlatform& platform, ConfigService& configService,
    NotificationManager& notifications, ClipboardService* clipboard
)
    : m_wayland(wayland), m_platform(platform), m_configService(configService),
      m_delivery(
          notifications, configService, clipboard,
          [this](const std::filesystem::path& path) { annotateSavedScreenshot(path); }
      ),
      m_annotation(
          wayland, configService, m_delivery,
          {
              .freeze = [this] { freezeForAnnotation(); },
              .captureRegion =
                  [this](const capture::ScreenshotOutputOptions& options) { captureRegionFromAnnotation(options); },
              .captureWindow =
                  [this](const capture::ScreenshotOutputOptions& options) { captureWindowFromAnnotation(options); },
              .defaultOptions = [this] { return m_annotationOptions; },
          }
      ) {}

ScreenshotService::~ScreenshotService() = default;

bool ScreenshotService::available() const noexcept { return m_wayland.extension<UmbrielScreenshots>().enabled(); }

void ScreenshotService::onOutputChange() {
  if (auto* editor = m_annotation.overlay()) {
    editor->onOutputChange();
  }
}

bool ScreenshotService::onPointerEvent(const PointerEvent& event) {
  auto* editor = m_annotation.overlay();
  return editor && editor->isActive() && editor->onPointerEvent(event);
}

bool ScreenshotService::onKeyboardEvent(const KeyboardEvent& event) {
  auto* editor = m_annotation.overlay();
  return editor && editor->isActive() && (editor->onKeyboardEvent(event) || event.pressed);
}

bool ScreenshotService::overlayBusy() const noexcept {
  return m_nativeCapture || (m_annotation.overlay() && m_annotation.overlay()->isActive());
}

std::expected<void, std::string> ScreenshotService::requestNativeCapture(
    UmbrielScreenshots::Kind kind, const capture::ScreenshotOutputOptions& options, const std::string& connector,
    ext_foreign_toplevel_handle_v1* window, bool fromEditor
) {
  if (!available()) {
    return std::unexpected("screen capture requires the umbriel-screen-capture-v1 protocol");
  }
  if (m_nativeCapture || (!fromEditor && overlayBusy())) {
    return std::unexpected("a screenshot overlay is already active");
  }
  if (kind != UmbrielScreenshots::Kind::PickColor
      && kind != UmbrielScreenshots::Kind::Outputs
      && !options.annotate
      && !capture::hasAnyOutput(options)) {
    return std::unexpected("no screenshot output enabled");
  }
  if (options.annotate && !fromEditor && kind != UmbrielScreenshots::Kind::Outputs) {
    rememberAnnotationCaptureTarget();
  }
  auto& native = m_wayland.extension<UmbrielScreenshots>();
  LogicalRect initial{};
  if (kind == UmbrielScreenshots::Kind::Region && options.rememberLastRegion) {
    initial = capture::loadRememberedRegion(m_configService).value_or(LogicalRect{});
  }
  if (!native.request(kind, connector, options.confirmRegion, options.freezeScreen, initial, window)) {
    return std::unexpected("cannot start screenshot request");
  }
  m_nativeCapture = options;
  return {};
}

void ScreenshotService::bindNativeScreenshots() {
  m_wayland.extension<UmbrielScreenshots>().setCompletion(
      [this, alive = std::weak_ptr(m_lifetime)](
          UmbrielScreenshots::Result result, UmbrielScreenshots::Kind kind, UmbrielScreenshots::Frame frame
      ) {
        if (!alive.expired()) {
          finishNativeCapture(result, kind, std::move(frame));
        }
      }
  );
}

std::expected<void, std::string>
ScreenshotService::captureFullscreenTarget(std::string_view token, const capture::ScreenshotOutputOptions& options) {
  if (token == "all" || token == "*") {
    return requestNativeCapture(UmbrielScreenshots::Kind::Desktop, options);
  }
  if (token == "pick" && capture::validOutputs(m_wayland).size() > 1) {
    return requestNativeCapture(UmbrielScreenshots::Kind::PickOutput, options);
  }
  if (token.empty() || token == "pick") {
    return requestNativeCapture(UmbrielScreenshots::Kind::Output, options);
  }
  auto output = capture::resolveOutputSelector(m_wayland, token);
  if (!output) {
    return std::unexpected(std::move(output).error());
  }
  const auto* out = m_wayland.findOutputByWl(*output);
  if (!out || out->connectorName.empty()) {
    return std::unexpected("no connector for the selected output");
  }
  return requestNativeCapture(UmbrielScreenshots::Kind::Output, options, out->connectorName);
}

std::expected<void, std::string>
ScreenshotService::captureFocusedWindow(const capture::ScreenshotOutputOptions& options) {
  return requestNativeCapture(UmbrielScreenshots::Kind::Window, options);
}

std::expected<void, std::string> ScreenshotService::captureRegion(const capture::ScreenshotOutputOptions& options) {
  return requestNativeCapture(UmbrielScreenshots::Kind::Region, options);
}

std::expected<void, std::string> ScreenshotService::beginColorPick() {
  return requestNativeCapture(UmbrielScreenshots::Kind::PickColor, {});
}

void ScreenshotService::captureFromBar(bool region, const capture::ScreenshotOutputOptions& options) {
  if (auto started = region ? captureRegion(options) : captureFullscreenTarget("pick", options); !started) {
    notifyError(started.error());
  }
}

void ScreenshotService::finishNativeCapture(
    UmbrielScreenshots::Result result, UmbrielScreenshots::Kind kind, UmbrielScreenshots::Frame frame
) {
  auto options = std::exchange(m_nativeCapture, std::nullopt);
  if (!options) {
    return;
  }
  if (options->rememberLastRegion && frame.region) {
    capture::rememberRegion(m_configService, *frame.region);
  }

  if (kind == UmbrielScreenshots::Kind::Outputs) {
    if (result == UmbrielScreenshots::Result::Ready) {
      m_annotation.applyFrozen(std::move(frame.frozen));
    } else {
      m_annotation.resumeAfterFailedFreeze();
      if (result == UmbrielScreenshots::Result::Failed) {
        notifyError("Failed to freeze the screen");
      }
    }
    return;
  }
  if (result == UmbrielScreenshots::Result::Cancelled) {
    return;
  }
  if (result == UmbrielScreenshots::Result::Failed) {
    notifyError("Screenshot failed");
    return;
  }
  if (kind == UmbrielScreenshots::Kind::PickColor) {
    m_delivery.deliverColor(frame.rgb);
    return;
  }
  if (frame.action != capture::ConfirmAction::None) {
    options->copyToClipboard = frame.action == capture::ConfirmAction::ForceClipboard;
    options->saveToFile = frame.action == capture::ConfirmAction::ForceSave;
    if (options->skipAnnotateOnCopySave) {
      options->annotate = false;
    }
  }
  playCaptureSound();
  const auto path = capture::needsScreenshotPath(*options)
      ? std::optional(makeScreenshotPath(*options, UmbrielScreenshots::fileLabel(kind)))
      : std::nullopt;
  capture::ScreenshotImage image{.image = std::move(frame.image)};
  if (options->showCursor || options->annotate) {
    image = capture::composeCapturedCursor(std::move(image.image), std::move(frame.cursor), options->annotate);
    if (options->showCursor && image.alternative) {
      std::swap(image.image, *image.alternative);
    }
    image.cursorVisible = options->showCursor;
  }
  deliverCaptureResult(std::move(image), *options, path);
}

void ScreenshotService::rememberAnnotationCaptureTarget() {
  m_annotationWindowId = m_platform.focusedCompositorWindowId();
}

wl_output* ScreenshotService::preferredCaptureOutput() const {
  if (wl_output* output = m_platform.preferredInteractiveOutput(); output != nullptr) {
    return output;
  }
  const auto outputs = capture::validOutputs(m_wayland);
  return outputs.empty() ? nullptr : outputs.front();
}

void ScreenshotService::beginAnnotation(
    RenderContext& renderContext, const capture::ScreenshotOutputOptions& options, bool freezeFirst
) {
  if (overlayBusy()) {
    return;
  }
  m_renderContext = &renderContext;
  m_annotationOptions = options;
  if (!ensureAnnotationOverlay()) {
    notifyError("Render context unavailable");
    return;
  }
  rememberAnnotationCaptureTarget();
  m_annotation.prepareLive(options);

  if (freezeFirst) {
    if (auto started = requestNativeCapture(UmbrielScreenshots::Kind::Outputs, options); !started) {
      notifyError(started.error());
    }
    return;
  }
  m_annotation.beginLive();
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

  m_renderContext = &renderContext;
  m_annotationOptions = options;

  // Done writes a new screenshot file rather than overwriting the source image.
  const std::optional<std::filesystem::path> destPath =
      capture::needsScreenshotPath(options) ? std::optional(makeScreenshotPath(options, "annotated")) : std::nullopt;
  rememberAnnotationCaptureTarget();
  beginImageAnnotation(std::move(*image), options, destPath);
  return {};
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

std::filesystem::path ScreenshotService::makeScreenshotPath(
    const capture::ScreenshotOutputOptions& options, const std::string& labelBase, int suffix
) const {
  // An open editor still holds the name its Done or Save will write to.
  return m_delivery.makePath(options, labelBase, suffix, m_annotation.heldPath());
}

bool ScreenshotService::ensureAnnotationOverlay() {
  if (m_renderContext == nullptr) {
    m_renderContext = PanelManager::instance().renderContext();
  }
  return m_annotation.ensure(m_renderContext);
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
  auto* editor = m_annotation.overlay();
  editor->hideForCapture();
  if (auto started = requestNativeCapture(UmbrielScreenshots::Kind::Outputs, m_annotationOptions, {}, nullptr, true);
      !started) {
    m_annotation.resumeAfterFailedFreeze();
    notifyError(started.error());
  }
}

void ScreenshotService::captureRegionFromAnnotation(const capture::ScreenshotOutputOptions& options) {
  if (!available()) {
    notifyError("Screen capture requires the umbriel-screen-capture-v1 protocol");
    return;
  }
  m_annotation.overlay()->cancel();
  if (auto started = requestNativeCapture(UmbrielScreenshots::Kind::Region, options, {}, nullptr, true); !started) {
    notifyError(started.error());
  }
}

void ScreenshotService::captureWindowFromAnnotation(const capture::ScreenshotOutputOptions& options) {
  if (!available()) {
    notifyError("Window capture requires the umbriel-screen-capture-v1 protocol");
    return;
  }
  if (!m_annotationWindowId || m_annotationWindowId->empty()) {
    notifyError("No window was focused when the editor opened");
    return;
  }
  auto* target = m_platform.extHandleForCompositorWindowId(*m_annotationWindowId);
  if (!target) {
    notifyError("The window that was focused when the editor opened is no longer available");
    return;
  }
  m_annotation.overlay()->cancel();
  if (auto started = requestNativeCapture(UmbrielScreenshots::Kind::Window, options, {}, target, true); !started) {
    notifyError(started.error());
  }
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
