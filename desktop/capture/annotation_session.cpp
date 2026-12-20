#include "capture/annotation_session.h"

#include "capture/screenshot_state.h"
#include "config/config_service.h"

namespace capture {

  AnnotationSession::AnnotationSession(
      WaylandConnection& wayland, ConfigService& configService, ScreenshotDelivery& delivery, Hooks hooks
  )
      : m_wayland(wayland), m_configService(configService), m_delivery(delivery), m_hooks(std::move(hooks)) {}

  AnnotationSession::~AnnotationSession() = default;

  bool AnnotationSession::ensure(RenderContext* renderContext) {
    if (renderContext == nullptr) {
      return false;
    }
    if (m_overlay == nullptr) {
      m_overlay = std::make_unique<AnnotationOverlay>();
    }
    m_overlay->initialize(m_wayland, renderContext);
    m_overlay->setStateSetter([this](std::string_view key, std::string_view value) {
      persistAnnotationToolState(m_configService, key, value);
    });
    m_overlay->setFailureCallback([this](const std::string& message) {
      m_pending.reset();
      m_delivery.notifyError(message);
    });
    m_overlay->setClosedCallback([this] {
      m_pending.reset();
      endSession();
    });
    m_overlay->setBackdropChangedCallback([this](const ScreenshotBackdropSettings& backdrop) {
      persistScreenshotBackdrop(m_configService, backdrop);
    });
    m_overlay->setFeedbackCallback([this](const std::string& message) { m_delivery.notifyError(message); });
    m_overlay->setFreezeCallback([this] {
      if (m_overlay != nullptr && m_overlay->isActive()) {
        m_hooks.freeze();
      }
    });
    m_overlay->setCaptureRegionCallback([this] {
      if (m_overlay == nullptr || !m_overlay->isActive()) {
        return;
      }
      ScreenshotOutputOptions options = m_pending.has_value() ? m_pending->options : m_hooks.defaultOptions();
      options.annotate = true;
      if (m_overlay->mode() != AnnotationMode::Live) {
        options.showCursor = m_overlay->cursorVisible();
      }
      m_hooks.captureRegion(std::move(options));
    });
    m_overlay->setCaptureWindowCallback([this] {
      if (m_overlay == nullptr || !m_overlay->isActive()) {
        return;
      }
      ScreenshotOutputOptions options = m_pending.has_value() ? m_pending->options : m_hooks.defaultOptions();
      options.annotate = true;
      m_hooks.captureWindow(std::move(options));
    });
    // Done applies the policy captured before the editor opened; Copy and Save apply it too, adding their own
    // output. Without one (frozen annotator) Copy and Save deliver only their own output.
    m_overlay->setExportCallback([this](ScreencopyImage image, AnnotationExport action) {
      if (m_exportInFlight) {
        return false;
      }
      ScreenshotOutputOptions options;
      std::optional<std::filesystem::path> destPath;
      if (m_pending.has_value()) {
        options = m_pending->options;
        destPath = m_pending->destPath;
      } else if (action == AnnotationExport::Done) {
        return true;
      } else {
        options = m_hooks.defaultOptions();
        options.saveToFile = false;
        options.copyToClipboard = false;
        options.pipeToCommand = false;
      }
      options.annotate = false;
      options.copyToClipboard = options.copyToClipboard || action == AnnotationExport::Copy;
      options.saveToFile = options.saveToFile || action == AnnotationExport::Save;
      if (options.saveToFile && !destPath.has_value()) {
        destPath = m_delivery.makePath(options, "annotated", 0, std::nullopt);
      }
      applyBackdrop(options);
      if (action == AnnotationExport::Done) {
        // The editor closes itself on Done; drop the policy now so a repeated Enter cannot deliver twice.
        m_pending.reset();
        m_delivery.deliver(std::move(image), options, destPath);
        return true;
      }
      // Failures keep the editor open so the edit is not lost; until the result is in, further exports are ignored.
      m_exportInFlight = true;
      m_delivery.deliver(
          std::move(image), options, destPath,
          [this, session = m_session, revision = m_overlay->contentRevision()](bool delivered) {
            // The editor this export came from may be gone; a newer one must stay untouched.
            if (session != m_session) {
              return;
            }
            m_exportInFlight = false;
            // Edits made while the export ran keep the editor, and its delivery policy, alive.
            if (delivered && m_overlay != nullptr && m_overlay->contentRevision() == revision) {
              m_pending.reset();
              m_overlay->cancel();
            }
          }
      );
      return true;
    });
    return true;
  }

  void AnnotationSession::endSession() {
    ++m_session;
    m_exportInFlight = false;
  }

  void AnnotationSession::prepareLive(const ScreenshotOutputOptions& options) {
    m_pending.reset();
    endSession();
    m_overlay->setToolState(loadAnnotationToolState(m_configService));
    m_overlay->setCursorVisible(options.showCursor);
  }

  void AnnotationSession::beginLive() {
    m_overlay->setFrozenScreenshots({});
    m_overlay->begin();
  }

  void AnnotationSession::beginImage(
      ScreenshotImage image, const ScreenshotOutputOptions& options, std::optional<std::filesystem::path> destPath,
      wl_output* output
  ) {
    m_pending = Pending{.options = options, .destPath = std::move(destPath)};
    endSession();
    m_overlay->setToolState(loadAnnotationToolState(m_configService));
    m_overlay->setCursorVisible(options.showCursor);
    m_overlay->setScreenshotBackdrop(loadScreenshotBackdrop(m_configService));
    m_overlay->beginImage(std::move(image), output);
  }

  void AnnotationSession::applyFrozen(std::vector<FrozenScreenshot> screenshots) {
    m_overlay->setFrozenScreenshots(std::move(screenshots));
    if (m_overlay->isActive()) {
      m_overlay->resumeAfterCapture();
    } else {
      m_overlay->begin();
    }
  }

  void AnnotationSession::resumeAfterFailedFreeze() {
    if (m_overlay != nullptr && m_overlay->isActive()) {
      m_overlay->resumeAfterCapture();
    }
  }

  void AnnotationSession::applyBackdrop(ScreenshotOutputOptions& options) const {
    if (m_overlay != nullptr && m_overlay->mode() == AnnotationMode::Image) {
      options.backdrop = resolveScreenshotBackdrop(m_overlay->screenshotBackdrop());
    }
  }

} // namespace capture
