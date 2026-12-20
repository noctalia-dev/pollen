#pragma once

#include "render/core/texture_manager.h"
#include "screenshot/annotate/document.h"

#include <cairo.h>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

class Image;
class Node;
class Renderer;

namespace screenshot::annotate {

  // The two cairo ink layers of a canvas, committed annotations and the one being drawn, each
  // uploaded to a texture by dirty rect and shown through an Image node.
  class CanvasLayers {
  public:
    CanvasLayers() = default;
    ~CanvasLayers();

    CanvasLayers(const CanvasLayers&) = delete;
    CanvasLayers& operator=(const CanvasLayers&) = delete;

    // Device size of the layers and the canvas-to-device scale, set by the surface's layout.
    void setGeometry(int deviceWidth, int deviceHeight, double canvasScale) noexcept;
    // The capture the annotations sample (blur, pixelate); owned by the caller.
    void setBackground(cairo_surface_t* background) noexcept { m_backgroundSurface = background; }
    [[nodiscard]] bool allocate(Renderer& renderer);
    // Adds both layer nodes to `canvas` at the given surface rect.
    void attach(Renderer& renderer, Node& canvas, float x, float y, float width, float height);
    // Frees textures and surfaces and forgets the nodes and dirty state.
    void release(Renderer& renderer);
    // Marks a freshly built scene: full committed redraw and one full active upload.
    void startScene();

    [[nodiscard]] Image* committedNode() const noexcept { return m_committedLayer; }
    [[nodiscard]] Image* activeNode() const noexcept { return m_activeLayer; }

    void invalidateCommitted() noexcept { m_committedNeedsFullRedraw = true; }
    void markCommittedCurrent(std::uint64_t generation) noexcept { m_renderedGeneration = generation; }
    [[nodiscard]] bool committedStale(std::uint64_t generation, bool gestureHere) const noexcept {
      return m_committedNeedsFullRedraw || (!gestureHere && m_renderedGeneration != generation);
    }
    void redrawCommitted(const Document& document, std::optional<std::size_t> skipIndex);
    // Paints one finished annotation onto the committed layer without a full redraw.
    void foldIntoCommitted(const Annotation& annotation);
    // Defers an active-layer repaint to the next frame; no bounds means the whole layer.
    void queueActiveRedraw(std::optional<AnnotationRect> changedBounds);
    [[nodiscard]] bool activeRedrawPending() const noexcept {
      return m_pendingActiveFullRedraw || m_pendingActiveBounds.has_value();
    }
    // Bounds of the pending repaint, or nothing for a full one.
    [[nodiscard]] std::optional<AnnotationRect> pendingActiveBounds() const noexcept {
      return m_pendingActiveFullRedraw ? std::nullopt : m_pendingActiveBounds;
    }
    // Repaints the active layer with `target` (nothing clears it) and an optional text caret in
    // its stroke color, limited to `changedBounds` when given.
    void paintActive(
        const Annotation* target, std::optional<AnnotationRect> caret, std::optional<AnnotationRect> changedBounds
    );
    void uploadDirty(Renderer& renderer);

  private:
    void markCommittedDirty(const AnnotationRect& logicalBounds);
    void markActiveDirty(const AnnotationRect& logicalBounds);
    void destroySurfaces() noexcept;

    Image* m_committedLayer = nullptr;
    Image* m_activeLayer = nullptr;
    TextureHandle m_committedTexture{};
    TextureHandle m_activeTexture{};
    cairo_surface_t* m_committedSurface = nullptr;
    cairo_surface_t* m_activeSurface = nullptr;
    cairo_surface_t* m_backgroundSurface = nullptr;

    std::optional<AnnotationRect> m_committedDirty;
    std::optional<AnnotationRect> m_activeDirty;
    AnnotationRect m_activePainted{};
    std::optional<AnnotationRect> m_pendingActiveBounds;
    bool m_pendingActiveFullRedraw = false;
    bool m_committedNeedsFullRedraw = true;
    std::uint64_t m_renderedGeneration = 0;

    double m_canvasScale = 1.0;
    int m_deviceWidth = 0;
    int m_deviceHeight = 0;
    std::vector<std::uint8_t> m_uploadScratch;
  };

} // namespace screenshot::annotate
