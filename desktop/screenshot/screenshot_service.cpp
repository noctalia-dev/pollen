#include "screenshot/screenshot_service.h"

#include "config/config_service.h"
#include "core/log.h"
#include "pipewire/sound_player.h"
#include "render/codecs/codecs.h"
#include "screenshot/color_pick.h"
#include "screenshot/file_naming.h"
#include "screenshot/output_selector.h"
#include "screenshot/remembered_state.h"
#include "shell/panel/panel_manager.h"
#include "shell/wayland/foreign_toplevels.h"
#include "umbriel/desktop_state.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <type_traits>
#include <utility>
#include <variant>

namespace {

  constexpr Logger kLog("screenshot");

  // Decoded file pixels stand in for a capture: straight RGBA, no cursor variant.
  [[nodiscard]] std::expected<screenshot::CapturedImage, std::string> loadImageForAnnotation(const std::string& path) {
    auto loaded = codecs::loadImageFile(path);
    if (!loaded) {
      return std::unexpected(loaded.error());
    }
    if (loaded->width <= 0 || loaded->height <= 0) {
      return std::unexpected("image has no pixels");
    }
    return screenshot::CapturedImage{
        .image = RgbaImage{.width = loaded->width, .height = loaded->height, .rgba = std::move(loaded->rgba)},
        .cursorStatus = screenshot::CursorToggleStatus::NotCaptured,
    };
  }

} // namespace

ScreenshotService::ScreenshotService(
    WaylandConnection& wayland, umbriel::DesktopState& platform, ConfigService& configService,
    NotificationManager& notifications, ClipboardService* clipboard
)
    : m_wayland(wayland), m_platform(platform), m_configService(configService), m_notifications(notifications),
      m_clipboard(clipboard), m_delivery(
                                  notifications, configService, clipboard,
                                  [this](const std::filesystem::path& path) { annotateSavedScreenshot(path); }
                              ),
      m_annotation(
          wayland, configService, m_delivery,
          {
              .freeze = [this] { freezeForAnnotation(); },
              .captureRegion =
                  [this](const screenshot::ScreenshotRequest& request) { captureRegionFromAnnotation(request); },
              .captureWindow =
                  [this](const screenshot::ScreenshotRequest& request) { captureWindowFromAnnotation(request); },
              .defaultRequest = [this] { return m_annotationRequest; },
          }
      ) {}

ScreenshotService::~ScreenshotService() = default;

bool ScreenshotService::available() const noexcept {
  return m_wayland.extension<screenshot::ScreenCaptureClient>().enabled();
}

void ScreenshotService::onOutputChange() {
  if (auto* editor = m_annotation.editor()) {
    editor->onOutputChange();
  }
}

bool ScreenshotService::onPointerEvent(const PointerEvent& event) {
  auto* editor = m_annotation.editor();
  return editor && editor->isActive() && editor->onPointerEvent(event);
}

bool ScreenshotService::onKeyboardEvent(const KeyboardEvent& event) {
  auto* editor = m_annotation.editor();
  return editor && editor->isActive() && (editor->onKeyboardEvent(event) || event.pressed);
}

bool ScreenshotService::overlayBusy() const noexcept {
  return m_nativeCapture || (m_annotation.editor() && m_annotation.editor()->isActive());
}

// Every native request, color pick included, goes through here: the client holds one request and one callback.
std::expected<void, std::string> ScreenshotService::requestNativeCapture(
    screenshot::ScreenCaptureClient::Kind kind, const screenshot::ScreenshotRequest& request,
    const std::string& connector, ext_foreign_toplevel_handle_v1* window, bool fromEditor
) {
  if (!available()) {
    return std::unexpected("screen capture requires the umbriel-screen-capture-v1 protocol");
  }
  if (m_nativeCapture || (!fromEditor && overlayBusy())) {
    return std::unexpected("a screenshot overlay is already active");
  }
  if (kind != screenshot::ScreenCaptureClient::Kind::PickColor
      && kind != screenshot::ScreenCaptureClient::Kind::Outputs
      && !request.capture.annotate
      && !screenshot::hasAnyOutput(request.delivery)) {
    return std::unexpected("no screenshot output enabled");
  }
  if (request.capture.annotate && !fromEditor && kind != screenshot::ScreenCaptureClient::Kind::Outputs) {
    rememberAnnotationCaptureTarget();
  }
  auto& native = m_wayland.extension<screenshot::ScreenCaptureClient>();
  screenshot::Region initial{};
  if (kind == screenshot::ScreenCaptureClient::Kind::Region && request.capture.rememberLastRegion) {
    initial = screenshot::loadRememberedRegion(m_configService).value_or(screenshot::Region{});
  }
  if (!native.request(kind, connector, request.capture, initial, window)) {
    return std::unexpected("cannot start screenshot request");
  }
  m_nativeCapture = request;
  return {};
}

void ScreenshotService::bindNativeScreenshots() {
  auto& native = m_wayland.extension<screenshot::ScreenCaptureClient>();
  native.setCompletion([this, alive = std::weak_ptr(m_lifetime)](
                           screenshot::ScreenCaptureClient::Kind kind, std::optional<screenshot::Region> region,
                           std::expected<screenshot::Capture, screenshot::ScreenCaptureClient::Failure> result
                       ) {
    if (!alive.expired()) {
      finishNativeCapture(kind, region, std::move(result));
    }
  });
  native.setHandler({
      .started =
          [this, alive = std::weak_ptr(m_lifetime)](bool locked) {
            if (!alive.expired()) {
              beginActionCapture(locked);
            }
          },
      .unavailable =
          [this, alive = std::weak_ptr(m_lifetime)] {
            if (!alive.expired()) {
              kLog.warn("another program handles Umbriel's screenshot actions");
              m_delivery.notifyError(
                  "Another program is handling screenshot shortcuts. Close it and restart Pollen Desktop."
              );
            }
          },
  });
  publishCaptureOptions();
  m_configService.addReloadCallback([this, alive = std::weak_ptr(m_lifetime)] {
    if (!alive.expired()) {
      publishCaptureOptions();
    }
  });
}

void ScreenshotService::publishCaptureOptions() {
  const auto capture = screenshot::screenshotRequest(m_configService.config()).capture;
  const auto initial = capture.rememberLastRegion ? screenshot::loadRememberedRegion(m_configService) : std::nullopt;
  m_wayland.extension<screenshot::ScreenCaptureClient>().handleActions(capture, initial.value_or(screenshot::Region{}));
}

// Umbriel is already capturing, so only the delivery is left to decide.
void ScreenshotService::beginActionCapture(bool locked) {
  auto request = screenshot::screenshotRequest(m_configService.config());
  // The editor would open behind the lock screen, or replace a drawing in progress.
  if (locked || (m_annotation.editor() && m_annotation.editor()->isActive())) {
    request.capture.annotate = false;
  }
  if (request.capture.annotate) {
    rememberAnnotationCaptureTarget();
  }
  m_nativeCapture = std::move(request);
}

std::expected<void, std::string>
ScreenshotService::captureOutput(std::string_view selector, const screenshot::ScreenshotRequest& request) {
  if (selector.empty()) {
    return requestNativeCapture(screenshot::ScreenCaptureClient::Kind::Output, request);
  }
  auto output = screenshot::resolveOutputSelector(m_wayland, selector);
  if (!output) {
    return std::unexpected(std::move(output).error());
  }
  const auto* out = m_wayland.outputs().find(*output);
  if (!out || out->connectorName.empty()) {
    return std::unexpected("no connector for the selected output");
  }
  return requestNativeCapture(screenshot::ScreenCaptureClient::Kind::Output, request, out->connectorName);
}

std::expected<void, std::string> ScreenshotService::pickOutput(const screenshot::ScreenshotRequest& request) {
  using Kind = screenshot::ScreenCaptureClient::Kind;
  return requestNativeCapture(
      screenshot::validOutputs(m_wayland).size() > 1 ? Kind::PickOutput : Kind::Output, request
  );
}

std::expected<void, std::string> ScreenshotService::captureAll(const screenshot::ScreenshotRequest& request) {
  return requestNativeCapture(screenshot::ScreenCaptureClient::Kind::Desktop, request);
}

std::expected<void, std::string> ScreenshotService::captureFocusedWindow(const screenshot::ScreenshotRequest& request) {
  return requestNativeCapture(screenshot::ScreenCaptureClient::Kind::Window, request);
}

std::expected<void, std::string> ScreenshotService::captureRegion(const screenshot::ScreenshotRequest& request) {
  return requestNativeCapture(screenshot::ScreenCaptureClient::Kind::Region, request);
}

std::expected<void, std::string> ScreenshotService::beginColorPick() {
  return requestNativeCapture(screenshot::ScreenCaptureClient::Kind::PickColor, {});
}

void ScreenshotService::captureFromBar(bool region, const screenshot::ScreenshotRequest& request) {
  if (auto started = region ? captureRegion(request) : pickOutput(request); !started) {
    m_delivery.notifyError(started.error());
  }
}

void ScreenshotService::finishNativeCapture(
    screenshot::ScreenCaptureClient::Kind kind, std::optional<screenshot::Region> region,
    std::expected<screenshot::Capture, screenshot::ScreenCaptureClient::Failure> result
) {
  auto request = std::exchange(m_nativeCapture, std::nullopt);
  if (!request) {
    return;
  }
  if (request->capture.rememberLastRegion && region) {
    screenshot::rememberRegion(m_configService, *region);
    publishCaptureOptions();
  }
  using Failure = screenshot::ScreenCaptureClient::Failure;
  if (!result) {
    if (kind == screenshot::ScreenCaptureClient::Kind::Outputs) {
      m_annotation.resumeAfterFailedFreeze();
    }
    if (result.error() == Failure::Failed) {
      m_delivery.notifyError(
          kind == screenshot::ScreenCaptureClient::Kind::Outputs ? "Failed to freeze the screen" : "Screenshot failed"
      );
    }
    return;
  }
  std::visit(
      [&](auto&& capture) {
        using T = std::decay_t<decltype(capture)>;
        if constexpr (std::is_same_v<T, screenshot::CapturedOutputs>) {
          m_annotation.applyFrozen(std::move(capture.frozen));
        } else if constexpr (std::is_same_v<T, screenshot::PickedColor>) {
          screenshot::deliverPickedColor(capture.rgb, m_notifications, m_clipboard);
        } else {
          static_assert(std::is_same_v<T, screenshot::CapturedFrame>);
          finishCapturedFrame(kind, std::move(*request), std::move(capture));
        }
      },
      std::move(*result)
  );
}

void ScreenshotService::finishCapturedFrame(
    screenshot::ScreenCaptureClient::Kind kind, screenshot::ScreenshotRequest request, screenshot::CapturedFrame frame
) {
  auto& capture = request.capture;
  auto& delivery = request.delivery;
  if (frame.action != screenshot::ConfirmAction::None) {
    delivery.copyToClipboard = frame.action == screenshot::ConfirmAction::ForceClipboard;
    delivery.saveToFile = frame.action == screenshot::ConfirmAction::ForceSave;
    if (capture.skipAnnotateOnCopySave) {
      capture.annotate = false;
    }
  }
  if (!capture.annotate && !screenshot::hasAnyOutput(delivery)) {
    m_delivery.notifyError("no screenshot output enabled");
    return;
  }
  playCaptureSound();
  const auto path = screenshot::needsScreenshotPath(delivery)
      ? std::optional(m_delivery.makePath(delivery, screenshot::fileLabel(kind), 0, m_annotation.heldPath()))
      : std::nullopt;
  const bool annotate = capture.annotate;
  screenshot::CapturedImage image{.image = std::move(frame.image)};
  if (capture.showCursor || annotate) {
    image = screenshot::composeCapturedCursor(std::move(image.image), std::move(frame.cursor), annotate);
    if (capture.showCursor && image.alternative) {
      std::swap(image.image, *image.alternative);
    }
    image.cursorVisible = capture.showCursor;
  }
  deliverCaptureResult(std::move(image), request, path);
}

void ScreenshotService::rememberAnnotationCaptureTarget() { m_annotationWindowId = m_platform.focusedWindowId(); }

wl_output* ScreenshotService::preferredCaptureOutput() const {
  if (wl_output* output = m_platform.preferredInteractiveOutput(); output != nullptr) {
    return output;
  }
  const auto outputs = screenshot::validOutputs(m_wayland);
  return outputs.empty() ? nullptr : outputs.front();
}

void ScreenshotService::beginAnnotation(
    RenderContext& renderContext, const screenshot::ScreenshotRequest& request, bool freezeFirst
) {
  if (overlayBusy()) {
    return;
  }
  m_renderContext = &renderContext;
  m_annotationRequest = request;
  if (!ensureAnnotationOverlay()) {
    m_delivery.notifyError("Render context unavailable");
    return;
  }
  rememberAnnotationCaptureTarget();
  m_annotation.prepareLive(request.capture);

  if (freezeFirst) {
    if (auto started = requestNativeCapture(screenshot::ScreenCaptureClient::Kind::Outputs, request); !started) {
      m_delivery.notifyError(started.error());
    }
    return;
  }
  m_annotation.beginLive();
}

std::expected<void, std::string> ScreenshotService::beginImageFileAnnotation(
    RenderContext& renderContext, const std::string& path, const screenshot::ScreenshotRequest& request
) {
  if (preferredCaptureOutput() == nullptr) {
    return std::unexpected("no usable output for the annotation editor");
  }
  auto image = loadImageForAnnotation(path);
  if (!image) {
    return std::unexpected(image.error());
  }

  m_renderContext = &renderContext;
  m_annotationRequest = request;

  // Done writes a new screenshot file rather than overwriting the source image.
  const std::optional<std::filesystem::path> destPath = screenshot::needsScreenshotPath(request.delivery)
      ? std::optional(m_delivery.makePath(request.delivery, "annotated", 0, m_annotation.heldPath()))
      : std::nullopt;
  rememberAnnotationCaptureTarget();
  beginImageAnnotation(std::move(*image), request, destPath);
  return {};
}

void ScreenshotService::deliverCaptureResult(
    screenshot::CapturedImage image, const screenshot::ScreenshotRequest& request,
    std::optional<std::filesystem::path> destPath
) {
  if (request.capture.annotate && image.image.width > 0 && image.image.height > 0) {
    beginImageAnnotation(std::move(image), request, std::move(destPath));
    return;
  }
  m_delivery.deliver(std::move(image.image), request.delivery, std::move(destPath));
}

bool ScreenshotService::ensureAnnotationOverlay() {
  if (m_renderContext == nullptr) {
    m_renderContext = PanelManager::instance().renderContext();
  }
  return m_annotation.ensure(m_renderContext);
}

void ScreenshotService::beginImageAnnotation(
    screenshot::CapturedImage image, const screenshot::ScreenshotRequest& request,
    std::optional<std::filesystem::path> destPath
) {
  if (!ensureAnnotationOverlay()) {
    kLog.warn("annotate requested but no render context is available; delivering unannotated");
    m_delivery.deliver(std::move(image.image), request.delivery, std::move(destPath));
    return;
  }
  m_annotation.beginImage(std::move(image), request, std::move(destPath), preferredCaptureOutput());
}

void ScreenshotService::freezeForAnnotation() {
  auto* editor = m_annotation.editor();
  editor->hideForCapture();
  if (auto started =
          requestNativeCapture(screenshot::ScreenCaptureClient::Kind::Outputs, m_annotationRequest, {}, nullptr, true);
      !started) {
    m_annotation.resumeAfterFailedFreeze();
    m_delivery.notifyError(started.error());
  }
}

void ScreenshotService::captureRegionFromAnnotation(const screenshot::ScreenshotRequest& request) {
  if (!available()) {
    m_delivery.notifyError("Screen capture requires the umbriel-screen-capture-v1 protocol");
    return;
  }
  m_annotation.editor()->cancel();
  if (auto started = requestNativeCapture(screenshot::ScreenCaptureClient::Kind::Region, request, {}, nullptr, true);
      !started) {
    m_delivery.notifyError(started.error());
  }
}

void ScreenshotService::captureWindowFromAnnotation(const screenshot::ScreenshotRequest& request) {
  if (!available()) {
    m_delivery.notifyError("Window capture requires the umbriel-screen-capture-v1 protocol");
    return;
  }
  if (!m_annotationWindowId || m_annotationWindowId->empty()) {
    m_delivery.notifyError("No window was focused when the editor opened");
    return;
  }
  auto* target = m_wayland.extension<ForeignToplevels>().extHandleForIdentifier(*m_annotationWindowId);
  if (!target) {
    m_delivery.notifyError("The window that was focused when the editor opened is no longer available");
    return;
  }
  m_annotation.editor()->cancel();
  if (auto started = requestNativeCapture(screenshot::ScreenCaptureClient::Kind::Window, request, {}, target, true);
      !started) {
    m_delivery.notifyError(started.error());
  }
}

void ScreenshotService::annotateSavedScreenshot(const std::filesystem::path& path) {
  if (overlayBusy()) {
    m_delivery.notifyError("A screenshot overlay is already active");
    return;
  }
  auto* renderContext = PanelManager::instance().renderContext();
  if (renderContext == nullptr) {
    m_delivery.notifyError("Render context unavailable");
    return;
  }
  if (const auto started = beginImageFileAnnotation(
          *renderContext, path.string(), screenshot::screenshotRequest(m_configService.config())
      );
      !started) {
    m_delivery.notifyError(started.error());
  }
}

void ScreenshotService::setSoundPlayer(SoundPlayer* soundPlayer) { m_soundPlayer = soundPlayer; }

void ScreenshotService::playCaptureSound() {
  if (m_soundPlayer != nullptr) {
    m_soundPlayer->play(SoundPlayer::kEventScreenCapture);
  }
}
