#include "screenshot/annotate/canvas_layers.h"

#include "core/log.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "screenshot/annotate/export.h"
#include "screenshot/annotate/geometry.h"
#include "screenshot/annotate/paint.h"
#include "ui/builders.h"
#include "ui/controls/image.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace screenshot::annotate {
  namespace {

    constexpr Logger kLog("annotate");

    constexpr double kDirtyPadding = 2.0;

    void clearCairoRect(cairo_t* cr, double x, double y, double width, double height) {
      cairo_save(cr);
      cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
      cairo_rectangle(cr, x, y, width, height);
      cairo_fill(cr);
      cairo_restore(cr);
    }

    // Grows a logical rect by the dirty padding and converts it to whole device pixels
    // clamped to the surface.
    AnnotationRect toDeviceRect(const AnnotationRect& logical, double scale, int deviceWidth, int deviceHeight) {
      if (logical.width <= 0.0 || logical.height <= 0.0) {
        return AnnotationRect{};
      }
      const double left = std::floor((logical.x - kDirtyPadding) * scale);
      const double top = std::floor((logical.y - kDirtyPadding) * scale);
      const double right = std::ceil((logical.x + logical.width + kDirtyPadding) * scale);
      const double bottom = std::ceil((logical.y + logical.height + kDirtyPadding) * scale);
      const double clampedLeft = std::clamp(left, 0.0, static_cast<double>(deviceWidth));
      const double clampedTop = std::clamp(top, 0.0, static_cast<double>(deviceHeight));
      const double clampedRight = std::clamp(right, 0.0, static_cast<double>(deviceWidth));
      const double clampedBottom = std::clamp(bottom, 0.0, static_cast<double>(deviceHeight));
      if (clampedRight <= clampedLeft || clampedBottom <= clampedTop) {
        return AnnotationRect{};
      }
      return AnnotationRect{
          .x = clampedLeft,
          .y = clampedTop,
          .width = clampedRight - clampedLeft,
          .height = clampedBottom - clampedTop,
      };
    }

  } // namespace

  CanvasLayers::~CanvasLayers() { destroySurfaces(); }

  void CanvasLayers::setGeometry(int deviceWidth, int deviceHeight, double canvasScale) noexcept {
    m_deviceWidth = deviceWidth;
    m_deviceHeight = deviceHeight;
    m_canvasScale = canvasScale;
  }

  bool CanvasLayers::allocate(Renderer& renderer) {
    const int deviceWidth = std::max(1, m_deviceWidth);
    const int deviceHeight = std::max(1, m_deviceHeight);
    m_committedSurface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, deviceWidth, deviceHeight);
    m_activeSurface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, deviceWidth, deviceHeight);
    m_committedTexture = renderer.textureManager().createEmpty(
        deviceWidth, deviceHeight, TextureDataFormat::Rgba, TextureFilter::Linear
    );
    m_activeTexture = renderer.textureManager().createEmpty(
        deviceWidth, deviceHeight, TextureDataFormat::Rgba, TextureFilter::Linear
    );
    return cairo_surface_status(m_committedSurface) == CAIRO_STATUS_SUCCESS
        && cairo_surface_status(m_activeSurface) == CAIRO_STATUS_SUCCESS
        && m_committedTexture.valid()
        && m_activeTexture.valid();
  }

  void CanvasLayers::attach(Renderer& renderer, Node& canvas, float x, float y, float width, float height) {
    const auto makeLayer = [&](const TextureHandle& handle) {
      auto layer = ui::image({.fit = ImageFit::Stretch, .width = width, .height = height});
      layer->setExternalTexture(renderer, handle);
      layer->setFit(ImageFit::Stretch);
      layer->setSize(width, height);
      layer->setPosition(x, y);
      return static_cast<Image*>(canvas.addChild(std::move(layer)));
    };
    m_committedLayer = makeLayer(m_committedTexture);
    m_activeLayer = makeLayer(m_activeTexture);
  }

  void CanvasLayers::release(Renderer& renderer) {
    renderer.textureManager().unload(m_committedTexture);
    renderer.textureManager().unload(m_activeTexture);
    destroySurfaces();
    m_backgroundSurface = nullptr;
    m_committedLayer = nullptr;
    m_activeLayer = nullptr;
    m_activePainted = AnnotationRect{};
    m_committedDirty.reset();
    m_activeDirty.reset();
  }

  void CanvasLayers::destroySurfaces() noexcept {
    for (cairo_surface_t** surface : {&m_committedSurface, &m_activeSurface}) {
      if (*surface != nullptr) {
        cairo_surface_destroy(*surface);
        *surface = nullptr;
      }
    }
  }

  void CanvasLayers::startScene() {
    m_committedNeedsFullRedraw = true;
    // createEmpty leaves texture contents undefined, and drivers hand back recycled memory, so
    // an unwritten layer shows whatever the last session drew. The committed layer is covered
    // by its full redraw; the active layer needs its cleared surface pushed once.
    m_activeDirty = AnnotationRect{
        .x = 0.0,
        .y = 0.0,
        .width = static_cast<double>(m_deviceWidth),
        .height = static_cast<double>(m_deviceHeight),
    };
  }

  void CanvasLayers::markCommittedDirty(const AnnotationRect& logicalBounds) {
    const AnnotationRect device = toDeviceRect(logicalBounds, m_canvasScale, m_deviceWidth, m_deviceHeight);
    if (device.width <= 0.0) {
      return;
    }
    m_committedDirty = m_committedDirty.has_value() ? unionRect(*m_committedDirty, device) : device;
  }

  void CanvasLayers::markActiveDirty(const AnnotationRect& logicalBounds) {
    const AnnotationRect device = toDeviceRect(logicalBounds, m_canvasScale, m_deviceWidth, m_deviceHeight);
    if (device.width <= 0.0) {
      return;
    }
    m_activeDirty = m_activeDirty.has_value() ? unionRect(*m_activeDirty, device) : device;
  }

  void CanvasLayers::redrawCommitted(const Document& document, std::optional<std::size_t> skipIndex) {
    if (m_committedSurface == nullptr) {
      return;
    }
    cairo_t* cr = cairo_create(m_committedSurface);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_scale(cr, m_canvasScale, m_canvasScale);
    renderAnnotations(cr, document.annotations(), m_backgroundSurface, m_canvasScale, skipIndex);
    cairo_destroy(cr);

    m_committedDirty = AnnotationRect{
        .x = 0.0,
        .y = 0.0,
        .width = static_cast<double>(m_deviceWidth),
        .height = static_cast<double>(m_deviceHeight),
    };
    m_committedNeedsFullRedraw = false;
    m_renderedGeneration = document.generation();
  }

  void CanvasLayers::foldIntoCommitted(const Annotation& annotation) {
    if (m_committedSurface == nullptr) {
      return;
    }
    const AnnotationRect bounds = annotationBounds(annotation);
    cairo_t* cr = cairo_create(m_committedSurface);
    cairo_scale(cr, m_canvasScale, m_canvasScale);
    cairo_rectangle(
        cr, bounds.x - kDirtyPadding, bounds.y - kDirtyPadding, bounds.width + (2.0 * kDirtyPadding),
        bounds.height + (2.0 * kDirtyPadding)
    );
    cairo_clip(cr);
    renderAnnotation(cr, annotation, m_backgroundSurface, m_canvasScale);
    cairo_destroy(cr);
    markCommittedDirty(bounds);
  }

  void CanvasLayers::queueActiveRedraw(std::optional<AnnotationRect> changedBounds) {
    if (!changedBounds.has_value()) {
      m_pendingActiveFullRedraw = true;
      m_pendingActiveBounds.reset();
      return;
    }
    if (!m_pendingActiveFullRedraw) {
      m_pendingActiveBounds =
          m_pendingActiveBounds.has_value() ? unionRect(*m_pendingActiveBounds, *changedBounds) : changedBounds;
    }
  }

  void CanvasLayers::paintActive(
      const Annotation* target, std::optional<AnnotationRect> caret, std::optional<AnnotationRect> changedBounds
  ) {
    if (m_activeSurface == nullptr) {
      return;
    }
    m_pendingActiveFullRedraw = false;
    m_pendingActiveBounds.reset();

    cairo_t* cr = cairo_create(m_activeSurface);
    std::optional<AnnotationRect> changedDevice;
    if (changedBounds.has_value()) {
      changedDevice = toDeviceRect(*changedBounds, m_canvasScale, m_deviceWidth, m_deviceHeight);
      if (changedDevice->width <= 0.0 || changedDevice->height <= 0.0) {
        cairo_destroy(cr);
        return;
      }
      clearCairoRect(cr, changedDevice->x, changedDevice->y, changedDevice->width, changedDevice->height);
      cairo_rectangle(cr, changedDevice->x, changedDevice->y, changedDevice->width, changedDevice->height);
      cairo_clip(cr);
    } else if (m_activePainted.width > 0.0 && m_activePainted.height > 0.0) {
      clearCairoRect(cr, m_activePainted.x, m_activePainted.y, m_activePainted.width, m_activePainted.height);
      markActiveDirty(
          AnnotationRect{
              .x = m_activePainted.x / m_canvasScale,
              .y = m_activePainted.y / m_canvasScale,
              .width = m_activePainted.width / m_canvasScale,
              .height = m_activePainted.height / m_canvasScale,
          }
      );
    }

    AnnotationRect bounds{};
    if (target != nullptr) {
      bounds = annotationBounds(*target);
      cairo_save(cr);
      cairo_scale(cr, m_canvasScale, m_canvasScale);
      renderAnnotation(cr, *target, m_backgroundSurface, m_canvasScale);
      if (caret.has_value()) {
        cairo_set_source_rgba(cr, target->stroke.r, target->stroke.g, target->stroke.b, target->stroke.a);
        cairo_rectangle(cr, caret->x, caret->y, caret->width, caret->height);
        cairo_fill(cr);
        bounds = unionRect(bounds, *caret);
      }
      cairo_restore(cr);
    }
    cairo_destroy(cr);

    const AnnotationRect device = toDeviceRect(bounds, m_canvasScale, m_deviceWidth, m_deviceHeight);
    m_activePainted = device;
    if (changedDevice.has_value()) {
      if (changedDevice->width > 0.0 && changedDevice->height > 0.0) {
        m_activeDirty = m_activeDirty.has_value() ? unionRect(*m_activeDirty, *changedDevice) : *changedDevice;
      }
    } else if (device.width > 0.0) {
      m_activeDirty = m_activeDirty.has_value() ? unionRect(*m_activeDirty, device) : device;
    }
  }

  void CanvasLayers::uploadDirty(Renderer& renderer) {
    const auto upload = [&](std::optional<AnnotationRect>& dirty, cairo_surface_t* surface, TextureHandle& texture,
                            Image* layer) {
      if (!dirty.has_value()) {
        return;
      }
      const AnnotationRect rect = *dirty;
      dirty.reset();
      if (surface == nullptr || !texture.valid()) {
        return;
      }
      const int x = static_cast<int>(rect.x);
      const int y = static_cast<int>(rect.y);
      const int width = static_cast<int>(rect.width);
      const int height = static_cast<int>(rect.height);
      if (width <= 0 || height <= 0) {
        return;
      }
      copyArgb32RectToRgba(surface, x, y, width, height, m_uploadScratch);
      if (m_uploadScratch.empty()) {
        return;
      }
      if (!renderer.textureManager().updateSubImage(
              texture, m_uploadScratch.data(), x, y, width, height, TextureDataFormat::Rgba
          )) {
        kLog.warn("annotation layer upload failed");
        return;
      }
      if (layer != nullptr) {
        layer->markTextureUpdated();
      }
    };

    upload(m_committedDirty, m_committedSurface, m_committedTexture, m_committedLayer);
    upload(m_activeDirty, m_activeSurface, m_activeTexture, m_activeLayer);
  }

} // namespace screenshot::annotate
