#pragma once

#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "screenshot/annotate/backdrop_preview.h"
#include "screenshot/annotate/canvas_layers.h"
#include "screenshot/annotate/document.h"
#include "screenshot/annotate/panels/backdrop_panel.h"
#include "screenshot/annotate/panels/capture_panel.h"
#include "screenshot/annotate/panels/stroke_panel.h"
#include "screenshot/annotate/panels/zoom_panel.h"
#include "screenshot/annotate/toolbar.h"
#include "screenshot/annotate/view_transform.h"
#include "screenshot/captured_image.h"

#include <cairo.h>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class Box;
class Image;
class InputArea;
class LayerSurface;
class Node;
class RenderContext;
class Renderer;
class WaylandConnection;
struct KeyboardEvent;
struct PointerEvent;
struct WaylandOutput;
struct wl_output;

namespace screenshot::annotate {

  // The annotator on one output: its layer surface and scene, the toolbar and panels the overlay
  // builds into it, and the canvas. The canvas is fitted to the surface (or, in Image mode, to the
  // capture), shown through a zoom/pan view, and painted from two cairo layers uploaded to
  // textures by dirty rect: committed annotations, and the one being drawn.
  class OutputSurface {
  public:
    OutputSurface(
        WaylandConnection& wayland, RenderContext* renderContext, const WaylandOutput& output,
        std::function<void(OutputSurface&)> prepareFrame
    );
    ~OutputSurface();

    OutputSurface(const OutputSurface&) = delete;
    OutputSurface& operator=(const OutputSurface&) = delete;

    [[nodiscard]] bool initialize();

    [[nodiscard]] wl_output* output() const noexcept { return m_output; }
    [[nodiscard]] LayerSurface& layer() const noexcept { return *m_surface; }
    [[nodiscard]] InputDispatcher& input() noexcept { return m_input; }
    [[nodiscard]] const InputDispatcher& input() const noexcept { return m_input; }
    [[nodiscard]] Node* sceneRoot() const noexcept { return m_sceneRoot.get(); }
    [[nodiscard]] InputArea* canvas() const noexcept { return m_canvas; }
    // Buffer scale the current scene was built for.
    [[nodiscard]] float bufferScale() const noexcept { return m_scale; }

    // Routes a pointer event that landed on this surface (`onTarget`) or continues a stream it
    // holds. A motion while the toolbar is being dragged is claimed but not dispatched. Returns
    // whether the surface took the event.
    bool dispatchPointer(const PointerEvent& event, bool onTarget, bool toolbarDragging);
    // Keys for a focused panel input; Escape hands focus back to the canvas, which commits the
    // input like clicking elsewhere.
    void sendKeyToFocusedInput(const KeyboardEvent& event);

    // Scene rebuild, in order: beginScene, the overlay builds the toolbar and panels into the
    // root and places the toolbar, layoutCanvas, layers().allocate, buildCanvas, finishScene.
    Node& beginScene(Renderer& renderer);
    // The whole surface, or with `image` (Image mode) the capture centered below the toolbar band,
    // leaving `backdropPadding` around it for the backdrop frame.
    void layoutCanvas(const RgbaImage* image, int backdropPadding);
    void dropScene() { m_sceneRoot.reset(); }
    // The canvas input area with the capture, both ink layers and the crop dimming; Image mode
    // adds the surround, backdrop preview and outline.
    [[nodiscard]] std::unique_ptr<InputArea>
    buildCanvas(Renderer& renderer, const RgbaImage* background, bool imageMode);
    // `toolbarDragging` keeps toolbar tooltips away while the toolbar moves.
    void finishScene(std::optional<AnnotationRect> crop, std::function<bool()> toolbarDragging);
    // False when the surface size or scale changed since the scene was built.
    [[nodiscard]] bool sceneCurrent() const;

    // Places the toolbar at `requested` (centered under the top edge without one), clamped onto
    // the surface, and drops the panels from it. Returns where it landed, or nothing before the
    // toolbar exists.
    std::optional<AnnotationPoint> placeToolbar(std::optional<AnnotationPoint> requested);

    [[nodiscard]] const AnnotationRect& canvasRect() const noexcept { return m_canvasRect; }
    [[nodiscard]] const ViewTransform& view() const noexcept { return m_view; }
    [[nodiscard]] AnnotationPoint toCanvas(double surfaceX, double surfaceY) const noexcept {
      return surfaceToCanvas(m_view, m_canvasRect, {.x = surfaceX, .y = surfaceY});
    }
    [[nodiscard]] AnnotationPoint toSurface(AnnotationPoint canvasPoint) const noexcept {
      return canvasToSurface(m_view, m_canvasRect, canvasPoint);
    }
    void setView(const ViewTransform& view, bool clampPan);
    void zoomAt(double anchorX, double anchorY, double factor);
    // Ctrl+drag panning, anchored at the press in surface coordinates.
    void beginPan(double surfaceX, double surfaceY);
    void panTo(double surfaceX, double surfaceY);
    // Zooms around the on-screen center of the canvas so the visible area expands in place.
    void zoomByStep(double factor);
    // Re-places the canvas nodes for the current view without rebuilding the scene: annotation
    // textures stay in canvas space and are simply displayed scaled.
    void applyView(std::optional<AnnotationRect> crop);
    void updateCropVisuals(std::optional<AnnotationRect> crop);

    [[nodiscard]] CanvasLayers& layers() noexcept { return m_layers; }
    // Swaps the displayed and sampled capture when the cursor toggle picked another image.
    void swapBackground(Renderer& renderer, const RgbaImage* background);
    // Image mode: the backdrop preview behind the canvas and the matching layer corner radius.
    void updateBackdropPreview(Renderer& renderer, const std::optional<Backdrop>& backdrop);

    // Parts the overlay builds into the scene and keeps current.
    Toolbar toolbar;
    StrokePanel strokePanel;
    ZoomPanel zoomPanel;
    CapturePanel capturePanel;
    BackdropPanel backdropPanel;
    bool pointerInside = false;

  private:
    void clampView();
    void releaseRaster(Renderer& renderer);

    WaylandConnection& m_wayland;
    RenderContext* m_renderContext = nullptr;
    wl_output* m_output = nullptr;
    std::unique_ptr<LayerSurface> m_surface;
    // m_sceneRoot must be destroyed before m_animations: ~Node() calls cancelForOwner().
    AnimationManager m_animations;
    std::unique_ptr<Node> m_sceneRoot;
    InputDispatcher m_input;

    InputArea* m_canvas = nullptr;
    Image* m_captureImage = nullptr;
    Box* m_imageOutline = nullptr;
    Box* m_dimTop = nullptr;
    Box* m_dimBottom = nullptr;
    Box* m_dimLeft = nullptr;
    Box* m_dimRight = nullptr;
    Box* m_cropFrame = nullptr;
    BackdropPreview m_backdropPreview;

    CanvasLayers m_layers;
    cairo_surface_t* m_backgroundSurface = nullptr;
    const RgbaImage* m_backgroundImage = nullptr;

    AnnotationRect m_canvasRect{};
    // Display lens over the fitted canvas: zoom + pan affect only where the canvas is shown
    // and how surface points map to canvas points (annotation_view.h).
    ViewTransform m_view{};
    AnnotationPoint m_panAnchor{};
    AnnotationPoint m_panStart{};
    double m_canvasScale = 1.0;
    int m_deviceWidth = 0;
    int m_deviceHeight = 0;
    float m_scale = 1.0F;
  };

} // namespace screenshot::annotate
