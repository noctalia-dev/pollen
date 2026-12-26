#pragma once

#include "config/config_types.h"
#include "screenshot/annotate/editor.h"
#include "screenshot/delivery.h"
#include "screenshot/editor_delivery.h"
#include "screenshot/options.h"
#include "screenshot/screen_capture_client.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class ClipboardService;
namespace umbriel {
  class DesktopState;
}
class ConfigService;
class NotificationManager;
class RenderContext;
class WaylandConnection;
class SoundPlayer;
struct KeyboardEvent;
struct PointerEvent;
struct wl_output;

class ScreenshotService {
public:
  ScreenshotService(
      WaylandConnection& wayland, umbriel::DesktopState& platform, ConfigService& configService,
      NotificationManager& notifications, ClipboardService* clipboard = nullptr
  );
  ~ScreenshotService();

  bool available() const noexcept;

  [[nodiscard]] std::expected<void, std::string> captureRegion(const screenshot::ScreenshotRequest& request);
  [[nodiscard]] std::expected<void, std::string> beginColorPick();
  void captureFromBar(bool region, const screenshot::ScreenshotRequest& request);
  // freezeFirst selects the frozen annotator (screenshot-annotate); otherwise the overlay
  // starts transparent over the running desktop (annotate).
  void beginAnnotation(RenderContext& renderContext, const screenshot::ScreenshotRequest& request, bool freezeFirst);
  // Opens the annotator on an image decoded from disk, with no capture involved.
  // Returns the reason when the file cannot be decoded or no output can host the editor.
  [[nodiscard]] std::expected<void, std::string> beginImageFileAnnotation(
      RenderContext& renderContext, const std::string& path, const screenshot::ScreenshotRequest& request
  );
  bool overlayBusy() const noexcept;

  void onOutputChange();

  bool onPointerEvent(const PointerEvent& event);
  bool onKeyboardEvent(const KeyboardEvent& event);
  // Register the completion handler and take over Umbriel's screenshot actions before dispatching requests.
  void bindNativeScreenshots();
  // An empty selector captures the focused output.
  [[nodiscard]] std::expected<void, std::string>
  captureOutput(std::string_view selector, const screenshot::ScreenshotRequest& request);
  // A single output is captured without asking.
  [[nodiscard]] std::expected<void, std::string> pickOutput(const screenshot::ScreenshotRequest& request);
  [[nodiscard]] std::expected<void, std::string> captureAll(const screenshot::ScreenshotRequest& request);
  [[nodiscard]] std::expected<void, std::string> captureFocusedWindow(const screenshot::ScreenshotRequest& request);

  void setSoundPlayer(SoundPlayer* soundPlayer);

private:
  std::expected<void, std::string> requestNativeCapture(
      screenshot::ScreenCaptureClient::Kind kind, const screenshot::ScreenshotRequest& request,
      const std::string& connector = {}, ext_foreign_toplevel_handle_v1* window = nullptr, bool fromEditor = false
  );
  void beginActionCapture(bool locked);
  void publishCaptureOptions();
  void finishNativeCapture(
      screenshot::ScreenCaptureClient::Kind kind, std::optional<screenshot::Region> region,
      std::expected<screenshot::Capture, screenshot::ScreenCaptureClient::Failure> result
  );
  void finishCapturedFrame(
      screenshot::ScreenCaptureClient::Kind kind, screenshot::ScreenshotRequest request, screenshot::CapturedFrame frame
  );
  [[nodiscard]] bool ensureAnnotationOverlay();
  void freezeForAnnotation();
  void captureRegionFromAnnotation(const screenshot::ScreenshotRequest& request);
  void captureWindowFromAnnotation(const screenshot::ScreenshotRequest& request);
  void beginImageAnnotation(
      screenshot::CapturedImage image, const screenshot::ScreenshotRequest& request,
      std::optional<std::filesystem::path> destPath
  );
  void deliverCaptureResult(
      screenshot::CapturedImage image, const screenshot::ScreenshotRequest& request,
      std::optional<std::filesystem::path> destPath
  );
  wl_output* preferredCaptureOutput() const;
  // A picker or the annotator takes compositor focus, so record the target before either opens.
  void rememberAnnotationCaptureTarget();
  void annotateSavedScreenshot(const std::filesystem::path& path);
  void playCaptureSound();

  WaylandConnection& m_wayland;
  umbriel::DesktopState& m_platform;
  ConfigService& m_configService;
  NotificationManager& m_notifications;
  ClipboardService* m_clipboard = nullptr;
  std::optional<screenshot::ScreenshotRequest> m_nativeCapture;
  screenshot::ScreenshotRequest m_annotationRequest{};
  RenderContext* m_renderContext = nullptr;
  std::optional<std::string> m_annotationWindowId;
  SoundPlayer* m_soundPlayer = nullptr;
  // Deferred callbacks check it so they never run after destruction.
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
  screenshot::Delivery m_delivery;
  screenshot::EditorDelivery m_annotation;
};
