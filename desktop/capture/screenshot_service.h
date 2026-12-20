#pragma once

#include "capture/annotation_overlay.h"
#include "capture/annotation_session.h"
#include "capture/screenshot_delivery.h"
#include "capture/umbriel_screenshots.h"
#include "config/config_types.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class ClipboardService;
class CompositorPlatform;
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
      WaylandConnection& wayland, CompositorPlatform& platform, ConfigService& configService,
      NotificationManager& notifications, ClipboardService* clipboard = nullptr
  );
  ~ScreenshotService();

  bool available() const noexcept;

  [[nodiscard]] std::expected<void, std::string> captureRegion(const capture::ScreenshotOutputOptions& options);
  [[nodiscard]] std::expected<void, std::string> beginColorPick();
  void captureFromBar(bool region, const capture::ScreenshotOutputOptions& options);
  // freezeFirst selects the frozen annotator (screenshot-annotate); otherwise the overlay
  // starts transparent over the running desktop (annotate).
  void beginAnnotation(RenderContext& renderContext, const capture::ScreenshotOutputOptions& options, bool freezeFirst);
  // Opens the annotator on an image decoded from disk, with no screencopy involved.
  // Returns the reason when the file cannot be decoded or no output can host the editor.
  [[nodiscard]] std::expected<void, std::string> beginImageFileAnnotation(
      RenderContext& renderContext, const std::string& path, const capture::ScreenshotOutputOptions& options
  );
  bool overlayBusy() const noexcept;

  void onOutputChange();

  bool onPointerEvent(const PointerEvent& event);
  bool onKeyboardEvent(const KeyboardEvent& event);
  // Register the completion handler before dispatching screenshot requests.
  void bindNativeScreenshots();
  // screenshot-fullscreen targets: "all"/"*", "pick", a monitor selector, or empty for the focused output.
  [[nodiscard]] std::expected<void, std::string>
  captureFullscreenTarget(std::string_view token, const capture::ScreenshotOutputOptions& options);
  [[nodiscard]] std::expected<void, std::string> captureFocusedWindow(const capture::ScreenshotOutputOptions& options);

  void setSoundPlayer(SoundPlayer* soundPlayer);

private:
  std::expected<void, std::string> requestNativeCapture(
      UmbrielScreenshots::Kind kind, const capture::ScreenshotOutputOptions& options, const std::string& connector = {},
      ext_foreign_toplevel_handle_v1* window = nullptr, bool fromEditor = false
  );
  void finishNativeCapture(
      UmbrielScreenshots::Result result, UmbrielScreenshots::Kind kind, UmbrielScreenshots::Frame frame
  );
  [[nodiscard]] bool ensureAnnotationOverlay();
  void freezeForAnnotation();
  void captureRegionFromAnnotation(const capture::ScreenshotOutputOptions& options);
  void captureWindowFromAnnotation(const capture::ScreenshotOutputOptions& options);
  void beginImageAnnotation(
      capture::ScreenshotImage image, const capture::ScreenshotOutputOptions& options,
      std::optional<std::filesystem::path> destPath
  );
  void deliverCaptureResult(
      capture::ScreenshotImage image, const capture::ScreenshotOutputOptions& options,
      std::optional<std::filesystem::path> destPath
  );
  wl_output* preferredCaptureOutput() const;
  // A picker or the annotator takes compositor focus, so record the target before either opens.
  void rememberAnnotationCaptureTarget();
  std::filesystem::path makeScreenshotPath(
      const capture::ScreenshotOutputOptions& options, const std::string& labelBase, int suffix = 0
  ) const;
  void annotateSavedScreenshot(const std::filesystem::path& path);
  void notifyError(const std::string& message);
  void playCaptureSound();

  WaylandConnection& m_wayland;
  CompositorPlatform& m_platform;
  ConfigService& m_configService;
  std::optional<capture::ScreenshotOutputOptions> m_nativeCapture;
  capture::ScreenshotOutputOptions m_annotationOptions{};
  RenderContext* m_renderContext = nullptr;
  std::optional<std::string> m_annotationWindowId;
  SoundPlayer* m_soundPlayer = nullptr;
  // Deferred callbacks check it so they never run after destruction.
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
  capture::ScreenshotDelivery m_delivery;
  capture::AnnotationSession m_annotation;
};
