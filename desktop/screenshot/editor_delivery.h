#pragma once

#include "screenshot/annotate/editor.h"
#include "screenshot/captured_image.h"
#include "screenshot/delivery.h"
#include "screenshot/export_gate.h"
#include "screenshot/options.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class ConfigService;
class RenderContext;
class WaylandConnection;
struct wl_output;

namespace screenshot {

  // The annotation editor and its delivery policy: what Done, Copy and Save deliver and where, the export in
  // flight, and the remembered tool state and backdrop. Captures it requests (freeze, region, window) go
  // back to the screenshot service through Hooks.
  class EditorDelivery {
  public:
    struct Hooks {
      std::function<void()> freeze;
      std::function<void(ScreenshotRequest request)> captureRegion;
      std::function<void(ScreenshotRequest request)> captureWindow;
      // The request for exports and captures when no capture policy is pending (live or frozen annotator).
      std::function<ScreenshotRequest()> defaultRequest;
    };

    EditorDelivery(WaylandConnection& wayland, ConfigService& configService, Delivery& delivery, Hooks hooks);
    ~EditorDelivery();

    EditorDelivery(const EditorDelivery&) = delete;
    EditorDelivery& operator=(const EditorDelivery&) = delete;

    // Creates the editor on first use and (re)binds its render context; false without one.
    [[nodiscard]] bool ensure(RenderContext* renderContext);
    // nullptr until ensure() first succeeds.
    [[nodiscard]] annotate::Editor* editor() const noexcept { return m_editor.get(); }

    // Live annotator: forget any pending policy and load the remembered tools.
    void prepareLive(const CaptureOptions& options);
    void beginLive();
    // Image editor for a capture; Done delivers it with `request` to `destPath`.
    void beginImage(
        CapturedImage image, const ScreenshotRequest& request, std::optional<std::filesystem::path> destPath,
        wl_output* output
    );
    // Frozen frames for the annotator's Freeze action (or a freeze-first start).
    void applyFrozen(std::vector<FrozenOutput> screenshots);
    void resumeAfterFailedFreeze();
    // Image-mode editors apply their backdrop panel to what they export.
    void applyBackdrop(DeliveryOptions& options) const;
    // The file name an open editor's Done or Save will write to.
    [[nodiscard]] std::optional<std::filesystem::path> heldPath() const {
      return m_pending.has_value() ? m_pending->destPath : std::nullopt;
    }

  private:
    struct Pending {
      ScreenshotRequest request{};
      std::optional<std::filesystem::path> destPath;
    };

    annotate::Editor::Host makeEditorHost();
    // The pending (or default) request for a capture the editor starts; its result comes back annotated.
    [[nodiscard]] ScreenshotRequest annotatedRequest() const;

    WaylandConnection& m_wayland;
    ConfigService& m_configService;
    Delivery& m_delivery;
    Hooks m_hooks;
    std::unique_ptr<annotate::Editor> m_editor;
    std::optional<Pending> m_pending;
    ExportGate m_exportGate;
  };

} // namespace screenshot
