#pragma once

#include "screenshot/annotate/background.h"
#include "screenshot/annotate/document.h"
#include "screenshot/annotate/gesture.h"
#include "screenshot/annotate/text_edit.h"
#include "screenshot/annotate/tool_settings.h"
#include "screenshot/annotate/toolbar.h"
#include "screenshot/annotate/toolbar_placement.h"
#include "screenshot/annotate/tools.h"
#include "screenshot/backdrop.h"
#include "screenshot/captured_image.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Button;
class Flex;
class Renderer;
class RenderContext;
class WaylandConnection;
struct KeyboardEvent;
struct PointerEvent;
struct wl_output;

namespace screenshot::annotate {

  class OutputSurface;

  class Editor {
  public:
    // What the editor asks of its owner. Empty members are skipped.
    struct Host {
      // Returns false when the request was not taken, so Done leaves the editor open.
      std::function<bool(RgbaImage image, AnnotationExport action)> exportImage;
      std::function<void()> freeze;
      std::function<void()> captureRegion;
      std::function<void()> captureWindow;
      std::function<void()> closed;
      std::function<void(const std::string& message)> failure;
      std::function<void(const std::string& message)> feedback;
      std::function<void(std::string_view key, std::string_view value)> setState;
      // Fired once when the editor closes, if the backdrop panel changed anything.
      std::function<void(const BackdropSettings& backdrop)> backdropChanged;
    };

    explicit Editor(Host host);
    ~Editor();

    void initialize(WaylandConnection& wayland, RenderContext* renderContext);

    // Image mode previews this backdrop around the capture and edits it from the backdrop panel; it is the
    // only source of the screenshot backdrop. Set it before beginImage(); the canvas reserves room for
    // the padding it starts with.
    void setScreenshotBackdrop(const BackdropSettings& backdrop);
    const BackdropSettings& screenshotBackdrop() const noexcept { return m_backdrop; }

    void setToolState(const AnnotationToolState& state);
    const AnnotationToolState& toolState() const noexcept { return m_tools.state(); }

    // Empty vector selects Live, a non-empty one Frozen.
    void setFrozenScreenshots(std::vector<FrozenOutput> frozen);
    void setCursorVisible(bool visible);
    bool cursorVisible() const noexcept;

    void begin();
    void beginImage(CapturedImage image, wl_output* target);
    // Drops the surfaces so a capture cannot contain the overlay; documents survive.
    void hideForCapture();
    void resumeAfterCapture();
    void cancel();
    void onOutputChange();

    bool isActive() const noexcept { return m_active; }
    // Changes whenever an export would give a different image than before.
    [[nodiscard]] std::uint64_t contentRevision() const noexcept;
    AnnotationMode mode() const noexcept { return m_background.mode(); }
    bool onPointerEvent(const PointerEvent& event);
    bool onKeyboardEvent(const KeyboardEvent& event);

  private:
    void ensureSurfaces();
    void destroySurfaces();
    bool surfacesMatchOutputs() const;
    void prepareFrame(OutputSurface& instance);
    void buildScene(OutputSurface& instance);
    void togglePanel(AnnotationPanel panel);
    bool closePopovers();
    void editBackdrop(const std::function<void(BackdropSettings&)>& edit);
    bool backdropPanelOpen() const;
    void refreshToolbar(OutputSurface& instance, Renderer* renderer);
    Toolbar::Actions toolbarActions(OutputSurface& instance);
    Toolbar::State toolbarState(const OutputSurface& instance);
    void applyCanvasView(OutputSurface& instance);
    void zoomViewTo(OutputSurface& instance, double anchorX, double anchorY, double factor);
    void zoomViewByButton(OutputSurface& instance, double factor);
    void resetView(OutputSurface& instance);
    void redrawActive(OutputSurface& instance, std::optional<AnnotationRect> changedBounds = std::nullopt);
    void abortWithError(const std::string& message);

    Document& documentFor(const OutputSurface& instance);
    OutputSurface* instanceForSurface(const void* surface);
    OutputSurface* exportTarget();
    void requestRedrawAll();
    void requestFullRefresh();

    void onCanvasPress(OutputSurface& instance, double x, double y, bool pressed);
    void onCanvasMotion(OutputSurface& instance, double x, double y);
    void finishGesture();

    void selectTool(AnnotationTool tool);
    void cycleFill(bool forward = true);
    void restyleText();
    // After a color or width change: restyle the text being edited and redraw.
    void toolsRestyled();
    void undo();
    void redo();
    void requestExport(AnnotationExport action);
    void requestFreeze();
    void requestCaptureRegion();
    void requestCaptureWindow();
    void toggleCursor(OutputSurface* instance = nullptr);
    void closeOverlay();

    void updateCropVisuals(OutputSurface& instance);

    WaylandConnection* m_wayland = nullptr;
    RenderContext* m_renderContext = nullptr;
    Host m_host;

    std::vector<std::unique_ptr<OutputSurface>> m_instances;
    std::unordered_map<wl_output*, Document> m_documents;

    Background m_background;
    ToolSettings m_tools;
    bool m_active = false;

    CanvasGesture m_gesture;

    // The surface a Ctrl+drag pan runs on.
    OutputSurface* m_panInstance = nullptr;

    TextEdit m_text;

    ToolbarPlacement m_toolbarDock;
    AnnotationPanel m_openPanel = AnnotationPanel::None;

    BackdropSettings m_backdrop;
    bool m_backdropEdited = false;
    // Export-relevant changes outside the documents: backdrop, cursor, frozen frames.
    std::uint64_t m_viewRevision = 0;
    // Padding the Image-mode canvas was fitted around. Fixed for the session because the document
    // stores annotations in canvas coordinates, so the canvas must not resize under them.
    int m_backdropLayoutPadding = 0;
  };

} // namespace screenshot::annotate
