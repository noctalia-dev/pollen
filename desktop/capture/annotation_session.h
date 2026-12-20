#pragma once

#include "capture/annotation_overlay.h"
#include "capture/screenshot_delivery.h"
#include "capture/screenshot_image.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class ConfigService;
class RenderContext;
class WaylandConnection;
struct wl_output;

namespace capture {

  // The annotation editor and its delivery policy: what Done, Copy and Save deliver and where, the export in
  // flight, and the remembered tool state and backdrop. Captures it requests (freeze, region, window) go
  // back to the screenshot service through Hooks.
  class AnnotationSession {
  public:
    struct Hooks {
      std::function<void()> freeze;
      std::function<void(ScreenshotOutputOptions options)> captureRegion;
      std::function<void(ScreenshotOutputOptions options)> captureWindow;
      // Options for exports when no capture policy is pending (live or frozen annotator).
      std::function<ScreenshotOutputOptions()> defaultOptions;
    };

    AnnotationSession(
        WaylandConnection& wayland, ConfigService& configService, ScreenshotDelivery& delivery, Hooks hooks
    );
    ~AnnotationSession();

    AnnotationSession(const AnnotationSession&) = delete;
    AnnotationSession& operator=(const AnnotationSession&) = delete;

    // Creates the overlay on first use and (re)binds its callbacks; false without a render context.
    [[nodiscard]] bool ensure(RenderContext* renderContext);
    // nullptr until ensure() first succeeds.
    [[nodiscard]] AnnotationOverlay* overlay() const noexcept { return m_overlay.get(); }

    // Live annotator: forget any pending policy and load the remembered tools.
    void prepareLive(const ScreenshotOutputOptions& options);
    void beginLive();
    // Image editor for a capture; Done delivers it with `options` to `destPath`.
    void beginImage(
        ScreenshotImage image, const ScreenshotOutputOptions& options, std::optional<std::filesystem::path> destPath,
        wl_output* output
    );
    // Frozen frames for the annotator's Freeze action (or a freeze-first start).
    void applyFrozen(std::vector<FrozenScreenshot> screenshots);
    void resumeAfterFailedFreeze();
    // Image-mode editors apply their backdrop panel to what they export.
    void applyBackdrop(ScreenshotOutputOptions& options) const;
    // The file name an open editor's Done or Save will write to.
    [[nodiscard]] std::optional<std::filesystem::path> heldPath() const {
      return m_pending.has_value() ? m_pending->destPath : std::nullopt;
    }

  private:
    struct Pending {
      ScreenshotOutputOptions options{};
      std::optional<std::filesystem::path> destPath;
    };

    // Detaches a running export from the editor it was started in.
    void endSession();

    WaylandConnection& m_wayland;
    ConfigService& m_configService;
    ScreenshotDelivery& m_delivery;
    Hooks m_hooks;
    std::unique_ptr<AnnotationOverlay> m_overlay;
    std::optional<Pending> m_pending;
    // A Copy or Save is being encoded; further exports are ignored so one edit is not delivered twice.
    bool m_exportInFlight = false;
    std::uint64_t m_session = 0;
  };

} // namespace capture
