#pragma once

#include "capture/annotation_overlay.h"
#include "capture/color_picker_overlay.h"
#include "capture/screenshot_backdrop.h"
#include "capture/screenshot_capture.h"
#include "capture/screenshot_delivery.h"
#include "capture/screenshot_region_overlay.h"
#include "capture/toplevel_thumbnail_capture.h"
#include "capture/umbriel_screenshots.h"
#include "config/config_types.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ClipboardService;
struct ClipboardFingerprint;
class CompositorPlatform;
class ConfigService;
class IpcService;
class NotificationManager;
class RenderContext;
class WaylandConnection;
class SoundPlayer;
struct KeyboardEvent;
struct PointerEvent;
struct wl_output;

namespace noctalia::cli {
  struct Command;
} // namespace noctalia::cli

class ScreenshotService {
public:
  ScreenshotService(
      WaylandConnection& wayland, CompositorPlatform& platform, ConfigService& configService,
      NotificationManager& notifications, ClipboardService* clipboard = nullptr
  );
  ~ScreenshotService();

  bool available() const noexcept;

  void captureFullscreen(const capture::ScreenshotOutputOptions& options, wl_output* output = nullptr);
  void captureFullscreenInteractive(RenderContext& renderContext, const capture::ScreenshotOutputOptions& options);
  void beginRegionCapture(
      RenderContext& renderContext, const capture::ScreenshotOutputOptions& options, bool rememberTarget = true
  );
  void beginFullscreenCapture(RenderContext& renderContext, const capture::ScreenshotOutputOptions& options);
  // freezeFirst selects the frozen annotator (screenshot-annotate); otherwise the overlay
  // starts transparent over the running desktop (annotate).
  void beginAnnotation(RenderContext& renderContext, const capture::ScreenshotOutputOptions& options, bool freezeFirst);
  // Freezes every output and opens the color picker; the pick lands on the clipboard as #RRGGBB.
  void beginColorPick(RenderContext& renderContext);
  // Opens the annotator on an image decoded from disk, with no screencopy involved.
  // Returns the reason when the file cannot be decoded or no output can host the editor.
  [[nodiscard]] std::expected<void, std::string> beginImageFileAnnotation(
      RenderContext& renderContext, const std::string& path, const capture::ScreenshotOutputOptions& options
  );
  bool overlayBusy() const noexcept;

  void onOutputChange();

  bool onPointerEvent(const PointerEvent& event);
  bool onKeyboardEvent(const KeyboardEvent& event);
  // Seat modifier change; refreshes the gesture cursor without pointer motion.
  void onModifiersChanged();

  static capture::ScreenshotOutputOptions outputOptionsFromConfig(const Config& config);

  // Hooks the compositor's native screenshot shortcuts (freeze preference, completions) to this service.
  void bindNativeScreenshots();
  // screenshot-fullscreen targets: "all"/"*", "pick", a monitor selector, or empty for the focused output.
  // Empty on success, else the complete "error: ...\n" IPC response.
  [[nodiscard]] std::string
  captureFullscreenTarget(const std::string& token, const capture::ScreenshotOutputOptions& options);
  // Captures the focused window. Empty on success, else the complete "error: ...\n" IPC response.
  [[nodiscard]] std::string captureFocusedWindow(const capture::ScreenshotOutputOptions& options);

  void setSoundPlayer(SoundPlayer* soundPlayer);

private:
  struct PendingCapture {
    wl_output* output = nullptr;
    std::optional<LogicalRect> region;
    capture::ScreenshotOutputOptions outputOptions{};
    // The file name is chosen when the capture starts, so it cannot repeat one an earlier capture took.
    std::string labelBase;
    int pathSuffix = 0;
  };

  struct CaptureBatch;

  enum class FreezeTarget : std::uint8_t { Region, Annotation, ColorPicker };

  // Delivery policy captured before the annotator opened, applied when the user hits Done.
  struct PendingDelivery {
    capture::ScreenshotOutputOptions options{};
    std::optional<std::filesystem::path> destPath;
  };

  // One capture on its way out, defined in the source file.

  void captureOutput(
      wl_output* output, std::optional<LogicalRect> region, const std::string& labelBase,
      const capture::ScreenshotOutputOptions& options, int pathSuffix = 0
  );
  void captureWindow(ext_foreign_toplevel_handle_v1* handle, const capture::ScreenshotOutputOptions& options);
  void ensureRegionOverlay();
  void startRegionOverlay(RenderContext& renderContext);
  void startFullscreenOverlay(RenderContext& renderContext);
  bool captureBusy() const noexcept;
  bool requestNativeCapture(
      UmbrielScreenshots::Kind kind, const capture::ScreenshotOutputOptions& options, const std::string& connector = {}
  );
  void finishNativeCapture(
      UmbrielScreenshots::Result result, UmbrielScreenshots::Kind kind, bool requested, UmbrielScreenshots::Frame frame
  );
  void scheduleFreezeCapture();
  void beginFreezeCapture();
  void startCaptureBatch(CaptureBatch batch);
  void finishCaptureBatch();
  void finishFreezeCapture();
  void abortFreezeCapture(const std::string& message);
  void cancelRegionCapture();
  void ensureAnnotationOverlay();
  // Detaches a running export from the editor it was started in.
  void endAnnotationSession();
  void ensureColorPickerOverlay();
  void deliverPickedColor(const capture::PickedColor& color);
  void beginImageAnnotation(
      capture::ScreenshotImage image, const capture::ScreenshotOutputOptions& options,
      std::optional<std::filesystem::path> destPath
  );
  capture::AnnotationToolState loadAnnotationToolState() const;
  void persistAnnotationToolState(std::string_view key, std::string_view value);
  void deliverFrozenRegion(LogicalRect region, wl_output* output, const capture::ScreenshotOutputOptions& options);
  void deliverFrozenGlobalRegion(LogicalRect globalRegion, const capture::ScreenshotOutputOptions& options);
  void captureGlobalRegion(LogicalRect globalRegion, const capture::ScreenshotOutputOptions& options);
  void completeFullscreenSelection(wl_output* output, const capture::ScreenshotOutputOptions& options);
  void startNextQueuedCapture();
  void startCapture(const PendingCapture& pending);
  void captureAllOutputs(const capture::ScreenshotOutputOptions& options);
  void deliverCaptureResult(
      capture::ScreenshotImage image, const capture::ScreenshotOutputOptions& options,
      std::optional<std::filesystem::path> destPath
  );
  void applyEditorBackdrop(capture::ScreenshotOutputOptions& options) const;
  void persistScreenshotBackdrop(const capture::ScreenshotBackdropSettings& backdrop);
  capture::ScreenshotBackdropSettings loadScreenshotBackdrop() const;
  void onCaptureComplete(
      std::optional<capture::ScreenshotImage> image, const std::string& error,
      const capture::ScreenshotOutputOptions& options, std::optional<std::filesystem::path> destPath
  );
  wl_output* preferredCaptureOutput() const;
  // Focused window: compositor window id (Hyprland mapping or exact identity backend), else the
  // wlr activated toplevel matched by title and app id. Exact-identity backends fail explicitly
  // while the id join is pending instead of falling back to the title join.
  std::expected<ext_foreign_toplevel_handle_v1*, std::string> resolveFocusedCaptureTarget() const;
  // A picker or the annotator takes compositor focus, so record the target before either opens.
  void rememberAnnotationCaptureTarget();
  ext_foreign_toplevel_handle_v1* liveAnnotationCaptureTarget() const;
  std::filesystem::path makeScreenshotPath(
      const capture::ScreenshotOutputOptions& options, const std::string& labelBase, int suffix = 0
  ) const;
  void annotateSavedScreenshot(const std::filesystem::path& path);
  void notifyError(const std::string& message);
  void rememberRegion(const LogicalRect& region);
  std::optional<LogicalRect> loadRememberedRegion() const;
  void playCaptureSound();

  WaylandConnection& m_wayland;
  CompositorPlatform& m_platform;
  NotificationManager& m_notifications;
  ConfigService& m_configService;
  ClipboardService* m_clipboard = nullptr;
  ScreenshotCapture m_capture;
  ToplevelThumbnailCapture m_toplevelCapture;
  std::unique_ptr<capture::ScreenshotRegionOverlay> m_regionOverlay;
  std::vector<PendingCapture> m_captureQueue;
  std::shared_ptr<CaptureBatch> m_captureBatch;
  std::optional<capture::ScreenshotOutputOptions> m_nativeCapture;
  capture::ScreenshotOutputOptions m_regionOutputOptions{};
  RenderContext* m_regionRenderContext = nullptr;
  bool m_regionFullscreenPick = false;
  std::vector<capture::FrozenScreenshot> m_frozenScreenshots;
  std::unique_ptr<capture::AnnotationOverlay> m_annotationOverlay;
  std::unique_ptr<capture::ColorPickerOverlay> m_colorPickerOverlay;
  ext_foreign_toplevel_handle_v1* m_annotationCaptureTarget = nullptr;
  std::string m_annotationCaptureError;
  std::optional<PendingDelivery> m_pendingDelivery;
  FreezeTarget m_freezeTarget = FreezeTarget::Region;
  bool m_freezeCaptureActive = false;
  SoundPlayer* m_soundPlayer = nullptr;
  // A Copy or Save from the annotator is being encoded; further exports are ignored so one edit is not delivered twice.
  bool m_annotationExportInFlight = false;
  std::uint64_t m_annotationSession = 0;
  // Deferred callbacks check it so they never run after destruction.
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
  capture::ScreenshotDelivery m_delivery;
};
