#include "screenshot/editor_delivery.h"

#include "config/config_service.h"
#include "screenshot/remembered_state.h"

namespace screenshot {

  EditorDelivery::EditorDelivery(
      WaylandConnection& wayland, ConfigService& configService, Delivery& delivery, Hooks hooks
  )
      : m_wayland(wayland), m_configService(configService), m_delivery(delivery), m_hooks(std::move(hooks)) {}

  EditorDelivery::~EditorDelivery() = default;

  bool EditorDelivery::ensure(RenderContext* renderContext) {
    if (renderContext == nullptr) {
      return false;
    }
    if (m_editor == nullptr) {
      m_editor = std::make_unique<annotate::Editor>(makeEditorHost());
    }
    m_editor->initialize(m_wayland, renderContext);
    return true;
  }

  annotate::Editor::Host EditorDelivery::makeEditorHost() {
    annotate::Editor::Host host;
    host.setState = [this](std::string_view key, std::string_view value) {
      persistAnnotationToolState(m_configService, key, value);
    };
    host.failure = [this](const std::string& message) {
      m_pending.reset();
      m_delivery.notifyError(message);
    };
    host.closed = [this] {
      m_pending.reset();
      m_exportGate.endSession();
    };
    host.backdropChanged = [this](const BackdropSettings& backdrop) {
      persistBackdropSettings(m_configService, backdrop);
    };
    host.feedback = [this](const std::string& message) { m_delivery.notifyError(message); };
    host.freeze = [this] {
      if (m_editor != nullptr && m_editor->isActive()) {
        m_hooks.freeze();
      }
    };
    host.captureRegion = [this] {
      if (m_editor == nullptr || !m_editor->isActive()) {
        return;
      }
      ScreenshotRequest request = annotatedRequest();
      if (m_editor->mode() != annotate::AnnotationMode::Live) {
        request.capture.showCursor = m_editor->cursorVisible();
      }
      m_hooks.captureRegion(std::move(request));
    };
    host.captureWindow = [this] {
      if (m_editor == nullptr || !m_editor->isActive()) {
        return;
      }
      m_hooks.captureWindow(annotatedRequest());
    };
    // Done applies the policy captured before the editor opened; Copy and Save apply it too, adding their own
    // output. Without one (frozen annotator) Copy and Save deliver only their own output.
    host.exportImage = [this](RgbaImage image, annotate::AnnotationExport action) {
      if (m_exportGate.inFlight()) {
        return false;
      }
      DeliveryOptions options;
      std::optional<std::filesystem::path> destPath;
      if (m_pending.has_value()) {
        options = m_pending->request.delivery;
        destPath = m_pending->destPath;
      } else if (action == annotate::AnnotationExport::Done) {
        return true;
      } else {
        options = m_hooks.defaultRequest().delivery;
        options.saveToFile = false;
        options.copyToClipboard = false;
        options.pipeToCommand = false;
      }
      options.copyToClipboard = options.copyToClipboard || action == annotate::AnnotationExport::Copy;
      options.saveToFile = options.saveToFile || action == annotate::AnnotationExport::Save;
      if (options.saveToFile && !destPath.has_value()) {
        destPath = m_delivery.makePath(options, "annotated", 0, std::nullopt);
      }
      applyBackdrop(options);
      if (action == annotate::AnnotationExport::Done) {
        // The editor closes itself on Done; drop the policy now so a repeated Enter cannot deliver twice.
        m_pending.reset();
        m_delivery.deliver(std::move(image), options, destPath);
        return true;
      }
      // Failures keep the editor open so the edit is not lost; until the result is in, further exports are ignored.
      m_delivery.deliver(
          std::move(image), options, destPath,
          [this, ticket = m_exportGate.begin(m_editor->contentRevision())](bool delivered) {
            // Edits made while the export ran keep the editor, and its delivery policy, alive.
            if (m_exportGate.complete(ticket, delivered, m_editor->contentRevision()) == ExportGate::Outcome::Close) {
              m_pending.reset();
              m_editor->cancel();
            }
          }
      );
      return true;
    };
    return host;
  }

  ScreenshotRequest EditorDelivery::annotatedRequest() const {
    ScreenshotRequest request = m_pending.has_value() ? m_pending->request : m_hooks.defaultRequest();
    request.capture.annotate = true;
    return request;
  }

  void EditorDelivery::prepareLive(const CaptureOptions& options) {
    m_pending.reset();
    m_exportGate.endSession();
    m_editor->setToolState(loadAnnotationToolState(m_configService));
    m_editor->setCursorVisible(options.showCursor);
  }

  void EditorDelivery::beginLive() {
    m_editor->setFrozenScreenshots({});
    m_editor->begin();
  }

  void EditorDelivery::beginImage(
      CapturedImage image, const ScreenshotRequest& request, std::optional<std::filesystem::path> destPath,
      wl_output* output
  ) {
    m_pending = Pending{.request = request, .destPath = std::move(destPath)};
    m_exportGate.endSession();
    m_editor->setToolState(loadAnnotationToolState(m_configService));
    m_editor->setCursorVisible(request.capture.showCursor);
    m_editor->setScreenshotBackdrop(loadBackdropSettings(m_configService));
    m_editor->beginImage(std::move(image), output);
  }

  void EditorDelivery::applyFrozen(std::vector<FrozenOutput> screenshots) {
    m_editor->setFrozenScreenshots(std::move(screenshots));
    if (m_editor->isActive()) {
      m_editor->resumeAfterCapture();
    } else {
      m_editor->begin();
    }
  }

  void EditorDelivery::resumeAfterFailedFreeze() {
    if (m_editor != nullptr && m_editor->isActive()) {
      m_editor->resumeAfterCapture();
    }
  }

  void EditorDelivery::applyBackdrop(DeliveryOptions& options) const {
    if (m_editor != nullptr && m_editor->mode() == annotate::AnnotationMode::Image) {
      options.backdrop = resolveBackdrop(m_editor->screenshotBackdrop());
    }
  }

} // namespace screenshot
