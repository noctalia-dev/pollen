#include "capture/annotation_surface.h"

#include "capture/annotation_raster.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/core/color.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/flex.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>
#include <utility>

namespace capture {
  namespace {

    constexpr Logger kLog("annotate");

    constexpr float kCropDimOpacity = 0.65F;
    constexpr float kCropFrameWidth = 2.0F;
    constexpr float kImageSurroundAlpha = 0.85F;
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

    bool uploadBackground(Renderer& renderer, Image& image, const ScreencopyImage& background) {
      return image.setSourceRaw(
          renderer, background.rgba.data(), background.rgba.size(), background.width, background.height,
          background.width * 4, PixmapFormat::RGBA, false
      );
    }

  } // namespace

  AnnotationSurface::AnnotationSurface(
      WaylandConnection& wayland, RenderContext* renderContext, const WaylandOutput& output,
      std::function<void(AnnotationSurface&)> prepareFrame
  )
      : m_wayland(wayland), m_renderContext(renderContext), m_output(output.output) {
    auto config = LayerSurfaceConfig{
        .nameSpace = "noctalia-annotate",
        .layer = LayerShellLayer::Overlay,
        .anchor = LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
        .width = 0,
        .height = 0,
        .exclusiveZone = -1,
        .keyboard = LayerShellKeyboard::Exclusive,
        .defaultWidth = static_cast<std::uint32_t>(output.logicalWidth),
        .defaultHeight = static_cast<std::uint32_t>(output.logicalHeight),
    };
    m_surface = std::make_unique<LayerSurface>(wayland, std::move(config));
    m_surface->setRenderContext(renderContext);
    m_surface->setAnimationManager(&m_animations);
    m_surface->setConfigureCallback([this](std::uint32_t /*width*/, std::uint32_t /*height*/) {
      m_surface->requestLayout();
    });
    m_surface->setPrepareFrameCallback(
        [this, prepareFrame = std::move(prepareFrame)](bool /*needsUpdate*/, bool /*needsLayout*/) {
          prepareFrame(*this);
        }
    );
  }

  AnnotationSurface::~AnnotationSurface() {
    if (m_renderContext != nullptr) {
      Renderer& renderer = m_surface->renderTarget().renderer();
      if (m_backdrop != nullptr) {
        m_backdrop->clear(renderer);
      }
      renderer.textureManager().unload(m_committedTexture);
      renderer.textureManager().unload(m_activeTexture);
    }
    for (cairo_surface_t* surface : {m_committedSurface, m_activeSurface, m_backgroundSurface}) {
      if (surface != nullptr) {
        cairo_surface_destroy(surface);
      }
    }
    m_input.setSceneRoot(nullptr);
    m_animations.cancelAll();
  }

  bool AnnotationSurface::initialize() { return m_surface->initialize(m_output); }

  bool AnnotationSurface::dispatchPointer(const PointerEvent& event, bool onTarget, bool toolbarDragging) {
    const auto x = static_cast<float>(event.sx);
    const auto y = static_cast<float>(event.sy);
    switch (event.type) {
    case PointerEvent::Type::Enter:
      if (onTarget) {
        pointerInside = true;
        m_input.pointerEnter(x, y, event.serial);
      }
      return onTarget;
    case PointerEvent::Type::Leave:
      if (onTarget || pointerInside) {
        pointerInside = false;
        m_input.pointerLeave();
        return true;
      }
      return false;
    case PointerEvent::Type::Motion:
      if (onTarget) {
        pointerInside = true;
      }
      if (onTarget || pointerInside) {
        if (!toolbarDragging) {
          m_input.pointerMotion(x, y, 0);
        }
        return true;
      }
      return false;
    case PointerEvent::Type::Button:
      if (onTarget) {
        pointerInside = true;
      }
      if (!onTarget && !pointerInside) {
        return false;
      }
      return m_input.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
    case PointerEvent::Type::Axis:
      if (onTarget || pointerInside) {
        return m_input.pointerAxis(
            x, y, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines
        );
      }
      return false;
    }
    return false;
  }

  void AnnotationSurface::sendKeyToFocusedInput(const KeyboardEvent& event) {
    if (event.pressed && KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
      m_input.setFocus(m_canvas);
    } else {
      m_input.keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
    }
    if (m_sceneRoot != nullptr && (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty())) {
      if (m_sceneRoot->layoutDirty()) {
        m_surface->requestLayout();
      } else {
        m_surface->requestRedraw();
      }
    }
  }

  void AnnotationSurface::releaseRaster(Renderer& renderer) {
    if (m_backdrop != nullptr) {
      m_backdrop->clear(renderer);
    }
    renderer.textureManager().unload(m_committedTexture);
    renderer.textureManager().unload(m_activeTexture);
    for (cairo_surface_t** surface : {&m_committedSurface, &m_activeSurface, &m_backgroundSurface}) {
      if (*surface != nullptr) {
        cairo_surface_destroy(*surface);
        *surface = nullptr;
      }
    }
    clearBlurCache();
  }

  Node& AnnotationSurface::beginScene(Renderer& renderer) {
    releaseRaster(renderer);
    m_canvas = nullptr;
    m_backdrop = nullptr;
    m_committedLayer = nullptr;
    m_activeLayer = nullptr;
    m_dimTop = m_dimBottom = m_dimLeft = m_dimRight = m_cropFrame = nullptr;
    toolbar = {};
    strokePanel = {};
    zoomPanel = {};
    capturePanel = {};
    m_backdropPreview.reset(renderer);
    backdropPanel = {};
    m_imageOutline = nullptr;
    m_activePainted = AnnotationRect{};
    m_committedDirty.reset();
    m_activeDirty.reset();

    m_scale = m_surface->effectiveBufferScale();
    m_sceneRoot = ui::node({
        .width = static_cast<float>(m_surface->width()),
        .height = static_cast<float>(m_surface->height()),
    });
    return *m_sceneRoot;
  }

  void AnnotationSurface::layoutCanvas(const ScreencopyImage* image, int backdropPadding) {
    const auto surfaceW = static_cast<double>(m_surface->width());
    const auto surfaceH = static_cast<double>(m_surface->height());

    if (image == nullptr) {
      m_canvasRect = AnnotationRect{.x = 0.0, .y = 0.0, .width = surfaceW, .height = surfaceH};
      m_canvasScale = std::max(0.1, static_cast<double>(m_scale));
      m_deviceWidth = static_cast<int>(m_surface->bufferWidthFor(m_surface->width()));
      m_deviceHeight = static_cast<int>(m_surface->bufferHeightFor(m_surface->height()));
      clampView();
      return;
    }

    // The capture shows at 1:1 device pixels when it fits below the toolbar, scaled down otherwise.
    // Anchored to the toolbar's default band, not its dragged position, so moving the toolbar
    // never reflows the canvas underneath it.
    const Flex* bar = toolbar.root();
    const double toolbarHeight = bar != nullptr ? static_cast<double>(bar->height()) : 0.0;
    const double areaTop = Style::spaceMd + toolbarHeight + Style::spaceLg;
    const double availableWidth = std::max(1.0, surfaceW - (2.0 * Style::spaceLg));
    const double availableHeight = std::max(1.0, surfaceH - areaTop - Style::spaceLg);
    const auto imageWidth = static_cast<double>(image->width);
    const auto imageHeight = static_cast<double>(image->height);
    // Room for the backdrop frame, so its preview stays on screen around a large capture.
    const double frame = 2.0 * static_cast<double>(backdropPadding);
    const double fitScale = std::max(
        {0.1, static_cast<double>(m_scale), (imageWidth + frame) / availableWidth,
         (imageHeight + frame) / availableHeight}
    );
    const double displayWidth = imageWidth / fitScale;
    const double displayHeight = imageHeight / fitScale;

    m_canvasRect = AnnotationRect{
        .x = (surfaceW - displayWidth) * 0.5,
        .y = areaTop + ((availableHeight - displayHeight) * 0.5),
        .width = displayWidth,
        .height = displayHeight,
    };
    m_canvasScale = fitScale;
    m_deviceWidth = image->width;
    m_deviceHeight = image->height;
    // A relayout keeps the user's zoom, but the pan must stay reachable in the new viewport.
    clampView();
  }

  bool AnnotationSurface::allocateLayers(Renderer& renderer) {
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

  std::unique_ptr<InputArea>
  AnnotationSurface::buildCanvas(Renderer& renderer, const ScreencopyImage* background, bool imageMode) {
    if (background != nullptr) {
      m_backgroundSurface = frozenToCairo(*background);
    }
    m_backgroundImage = background;

    const auto surfaceW = static_cast<float>(m_surface->width());
    const auto surfaceH = static_cast<float>(m_surface->height());
    const AnnotationRect canvasView = viewRect(m_view, m_canvasRect);
    const auto canvasX = static_cast<float>(canvasView.x);
    const auto canvasY = static_cast<float>(canvasView.y);
    const auto canvasW = static_cast<float>(canvasView.width);
    const auto canvasH = static_cast<float>(canvasView.height);

    auto canvas = ui::inputArea({
        .acceptedButtons = InputArea::buttonMask(BTN_LEFT),
        .cursorShape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR,
        .focusable = true,
        .width = surfaceW,
        .height = surfaceH,
    });

    if (imageMode) {
      canvas->addChild(
          ui::box({
              .fill = colorSpecFromRole(ColorRole::Surface),
              .width = surfaceW,
              .height = surfaceH,
              .opacity = kImageSurroundAlpha,
              .configure = [](Box& box) { box.setPosition(0.0F, 0.0F); },
          })
      );
      m_backdropPreview.attach(*canvas);
    }

    if (background != nullptr) {
      auto backdrop = ui::image({.fit = ImageFit::Stretch, .width = canvasW, .height = canvasH});
      if (!uploadBackground(renderer, *backdrop, *background)) {
        kLog.warn("failed to upload annotation backdrop");
      }
      backdrop->setFit(ImageFit::Stretch);
      backdrop->setSize(canvasW, canvasH);
      backdrop->setPosition(canvasX, canvasY);
      m_backdrop = static_cast<Image*>(canvas->addChild(std::move(backdrop)));
    }

    const auto makeLayer = [&](const TextureHandle& handle) {
      auto layer = ui::image({.fit = ImageFit::Stretch, .width = canvasW, .height = canvasH});
      layer->setExternalTexture(renderer, handle);
      layer->setFit(ImageFit::Stretch);
      layer->setSize(canvasW, canvasH);
      layer->setPosition(canvasX, canvasY);
      return static_cast<Image*>(canvas->addChild(std::move(layer)));
    };
    m_committedLayer = makeLayer(m_committedTexture);
    m_activeLayer = makeLayer(m_activeTexture);

    if (imageMode) {
      // Box borders paint inward without changing the canvas or exported pixels.
      m_imageOutline = static_cast<Box*>(canvas->addChild(
          ui::box({
              .fill = fixedColorSpec(rgba(0.0F, 0.0F, 0.0F, 0.0F)),
              .border = colorSpecFromRole(ColorRole::OutlineVariant),
              .borderWidth = Style::borderWidth,
              .radius = 0.0F,
              .width = canvasW,
              .height = canvasH,
              .configure = [canvasX, canvasY](Box& box) { box.setPosition(canvasX, canvasY); },
          })
      ));
    }

    const auto makeDimStrip = [&] {
      auto strip = ui::box({
          // Fixed black scrim so the cropped-away area darkens under every theme.
          .fill = fixedColorSpec(rgba(0.0F, 0.0F, 0.0F, 1.0F)),
          .width = 0.0F,
          .height = 0.0F,
          .opacity = kCropDimOpacity,
          .visible = false,
          .configure = [](Box& box) { box.setPosition(0.0F, 0.0F); },
      });
      return static_cast<Box*>(canvas->addChild(std::move(strip)));
    };
    m_dimTop = makeDimStrip();
    m_dimBottom = makeDimStrip();
    m_dimLeft = makeDimStrip();
    m_dimRight = makeDimStrip();

    Color frameColor = colorForRole(ColorRole::Primary);
    frameColor.a = 1.0F;
    m_cropFrame = static_cast<Box*>(canvas->addChild(
        ui::box({
            .visible = false,
            .configure = [frameColor](Box& box) { box.setBorder(fixedColorSpec(frameColor), kCropFrameWidth); },
        })
    ));

    m_canvas = canvas.get();
    return canvas;
  }

  void AnnotationSurface::finishScene(std::optional<AnnotationRect> crop, std::function<bool()> toolbarDragging) {
    m_surface->setSceneRoot(m_sceneRoot.get());
    m_input.setSceneRoot(m_sceneRoot.get());
    m_input.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
      m_wayland.setCursorShape(serial, shape);
    });
    // Toolbar tooltips are xdg_popups parented to this layer surface, and they must die
    // before it does; the overlay force-destroys them on teardown.
    m_input.setHoverChangeCallback([this,
                                    toolbarDragging = std::move(toolbarDragging)](InputArea* /*old*/, InputArea* next) {
      if (const Flex* bar = toolbar.root(); next != nullptr && bar != nullptr) {
        // Open toward the roomier half of the output so the popup stays clear of the movable toolbar.
        const float toolbarCenterY = bar->y() + (bar->height() * 0.5F);
        const float surfaceCenterY = static_cast<float>(m_surface->height()) * 0.5F;
        next->setTooltipPlacement(toolbarCenterY <= surfaceCenterY ? TooltipPlacement::Below : TooltipPlacement::Above);
      }
      TooltipManager::instance().onHoverChange(toolbarDragging() ? nullptr : next, m_surface->layerSurface(), m_output);
    });
    m_input.setFocus(m_canvas);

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
    updateCropVisuals(crop);
  }

  bool AnnotationSurface::sceneCurrent() const {
    return m_sceneRoot != nullptr
        && static_cast<std::uint32_t>(std::round(m_sceneRoot->width())) == m_surface->width()
        && static_cast<std::uint32_t>(std::round(m_sceneRoot->height())) == m_surface->height()
        && std::abs(m_scale - m_surface->effectiveBufferScale()) <= 0.001F;
  }

  std::optional<AnnotationPoint> AnnotationSurface::placeToolbar(std::optional<AnnotationPoint> requested) {
    Flex* bar = toolbar.root();
    if (bar == nullptr) {
      return std::nullopt;
    }
    const auto surfaceW = static_cast<float>(m_surface->width());
    const auto surfaceH = static_cast<float>(m_surface->height());
    const float width = bar->width();
    const float height = bar->height();
    const float maxX = std::max(kAnnotationPanelEdgeMargin, surfaceW - width - kAnnotationPanelEdgeMargin);
    const float maxY = std::max(kAnnotationPanelEdgeMargin, surfaceH - height - kAnnotationPanelEdgeMargin);

    float x = std::max(Style::spaceMd, (surfaceW - width) * 0.5F);
    float y = Style::spaceMd;
    if (requested.has_value()) {
      x = static_cast<float>(requested->x);
      y = static_cast<float>(requested->y);
    }
    x = std::clamp(x, kAnnotationPanelEdgeMargin, maxX);
    y = std::clamp(y, kAnnotationPanelEdgeMargin, maxY);
    bar->setPosition(x, y);

    backdropPanel.position(*bar, surfaceW, surfaceH);
    strokePanel.position(*bar, toolbar.anchor(AnnotationPanel::Stroke), surfaceW, surfaceH);
    zoomPanel.position(*bar, toolbar.anchor(AnnotationPanel::Zoom), surfaceW, surfaceH);
    capturePanel.position(*bar, toolbar.anchor(AnnotationPanel::Capture), surfaceW, surfaceH);
    return AnnotationPoint{.x = static_cast<double>(x), .y = static_cast<double>(y)};
  }

  void AnnotationSurface::clampView() {
    m_view = clampViewPan(
        m_view, m_canvasRect, static_cast<double>(m_surface->width()), static_cast<double>(m_surface->height())
    );
  }

  void AnnotationSurface::setView(const ViewTransform& view, bool clampPan) {
    m_view = view;
    if (clampPan) {
      clampView();
    }
  }

  void AnnotationSurface::zoomAt(double anchorX, double anchorY, double factor) {
    m_view = zoomViewAt(m_view, m_canvasRect, anchorX, anchorY, factor);
    clampView();
  }

  void AnnotationSurface::beginPan(double surfaceX, double surfaceY) {
    m_panAnchor = AnnotationPoint{.x = surfaceX, .y = surfaceY};
    m_panStart = AnnotationPoint{.x = m_view.panX, .y = m_view.panY};
  }

  void AnnotationSurface::panTo(double surfaceX, double surfaceY) {
    m_view.panX = m_panStart.x + (surfaceX - m_panAnchor.x);
    m_view.panY = m_panStart.y + (surfaceY - m_panAnchor.y);
    clampView();
  }

  void AnnotationSurface::zoomByStep(double factor) {
    const AnnotationRect v = viewRect(m_view, m_canvasRect);
    const auto surfaceW = static_cast<double>(m_surface->width());
    const auto surfaceH = static_cast<double>(m_surface->height());
    const double left = std::clamp(v.x, 0.0, surfaceW);
    const double right = std::clamp(v.x + v.width, 0.0, surfaceW);
    const double top = std::clamp(v.y, 0.0, surfaceH);
    const double bottom = std::clamp(v.y + v.height, 0.0, surfaceH);
    const double anchorX = right > left ? (left + right) * 0.5 : surfaceW * 0.5;
    const double anchorY = bottom > top ? (top + bottom) * 0.5 : surfaceH * 0.5;
    zoomAt(anchorX, anchorY, factor);
  }

  void AnnotationSurface::applyView(std::optional<AnnotationRect> crop) {
    const AnnotationRect v = viewRect(m_view, m_canvasRect);
    const auto x = static_cast<float>(v.x);
    const auto y = static_cast<float>(v.y);
    const auto width = static_cast<float>(v.width);
    const auto height = static_cast<float>(v.height);
    for (Image* layer : {m_backdrop, m_committedLayer, m_activeLayer}) {
      if (layer != nullptr) {
        layer->setSize(width, height);
        layer->setPosition(x, y);
      }
    }
    if (m_imageOutline != nullptr) {
      m_imageOutline->setSize(width, height);
      m_imageOutline->setPosition(x, y);
    }
    updateCropVisuals(crop);
    if (m_sceneRoot == nullptr) {
      return;
    }
    // Backdrop preview texture work stays in prepareFrame (updateBackdropPreview there),
    // which runs under the RenderContext's makeCurrent; input paths must not upload textures.
    if (m_sceneRoot->layoutDirty()) {
      m_surface->requestLayout();
    } else {
      m_surface->requestRedraw();
    }
  }

  void AnnotationSurface::updateCropVisuals(std::optional<AnnotationRect> crop) {
    if (m_dimTop == nullptr) {
      return;
    }
    const auto hide = [&] {
      for (Box* box : {m_dimTop, m_dimBottom, m_dimLeft, m_dimRight, m_cropFrame}) {
        if (box != nullptr) {
          box->setVisible(false);
        }
      }
    };
    if (!crop.has_value() || crop->width <= 0.0 || crop->height <= 0.0) {
      hide();
      return;
    }

    const AnnotationRect canvasView = viewRect(m_view, m_canvasRect);
    const auto left = static_cast<float>(canvasView.x);
    const auto top = static_cast<float>(canvasView.y);
    const auto right = static_cast<float>(canvasView.x + canvasView.width);
    const auto bottom = static_cast<float>(canvasView.y + canvasView.height);
    const AnnotationPoint holeStart = toSurface({.x = crop->x, .y = crop->y});
    const AnnotationPoint holeEnd = toSurface({.x = crop->x + crop->width, .y = crop->y + crop->height});
    const float holeX0 = std::clamp(static_cast<float>(holeStart.x), left, right);
    const float holeY0 = std::clamp(static_cast<float>(holeStart.y), top, bottom);
    const float holeX1 = std::clamp(static_cast<float>(holeEnd.x), left, right);
    const float holeY1 = std::clamp(static_cast<float>(holeEnd.y), top, bottom);
    if (holeX1 <= holeX0 || holeY1 <= holeY0) {
      hide();
      return;
    }

    m_dimTop->setVisible(true);
    m_dimTop->setPosition(left, top);
    m_dimTop->setSize(right - left, holeY0 - top);
    m_dimBottom->setVisible(true);
    m_dimBottom->setPosition(left, holeY1);
    m_dimBottom->setSize(right - left, bottom - holeY1);
    m_dimLeft->setVisible(true);
    m_dimLeft->setPosition(left, holeY0);
    m_dimLeft->setSize(holeX0 - left, holeY1 - holeY0);
    m_dimRight->setVisible(true);
    m_dimRight->setPosition(holeX1, holeY0);
    m_dimRight->setSize(right - holeX1, holeY1 - holeY0);

    if (m_cropFrame != nullptr) {
      m_cropFrame->setVisible(true);
      m_cropFrame->setPosition(holeX0 - kCropFrameWidth, holeY0 - kCropFrameWidth);
      m_cropFrame->setSize((holeX1 - holeX0) + (kCropFrameWidth * 2.0F), (holeY1 - holeY0) + (kCropFrameWidth * 2.0F));
    }
  }

  void AnnotationSurface::markCommittedDirty(const AnnotationRect& logicalBounds) {
    const AnnotationRect device = toDeviceRect(logicalBounds, m_canvasScale, m_deviceWidth, m_deviceHeight);
    if (device.width <= 0.0) {
      return;
    }
    m_committedDirty = m_committedDirty.has_value() ? unionRect(*m_committedDirty, device) : device;
  }

  void AnnotationSurface::markActiveDirty(const AnnotationRect& logicalBounds) {
    const AnnotationRect device = toDeviceRect(logicalBounds, m_canvasScale, m_deviceWidth, m_deviceHeight);
    if (device.width <= 0.0) {
      return;
    }
    m_activeDirty = m_activeDirty.has_value() ? unionRect(*m_activeDirty, device) : device;
  }

  void AnnotationSurface::redrawCommitted(const AnnotationDocument& document, std::optional<std::size_t> skipIndex) {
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

  void AnnotationSurface::foldIntoCommitted(const Annotation& annotation) {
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

  void AnnotationSurface::queueActiveRedraw(std::optional<AnnotationRect> changedBounds) {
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

  void AnnotationSurface::paintActive(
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

  void AnnotationSurface::uploadDirty(Renderer& renderer) {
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
        layer->markPaintDirty();
      }
    };

    upload(m_committedDirty, m_committedSurface, m_committedTexture, m_committedLayer);
    upload(m_activeDirty, m_activeSurface, m_activeTexture, m_activeLayer);
  }

  void AnnotationSurface::swapBackground(Renderer& renderer, const ScreencopyImage* background) {
    if (background == m_backgroundImage) {
      return;
    }
    if (background != nullptr && m_backdrop != nullptr) {
      m_backdrop->clear(renderer);
      if (!uploadBackground(renderer, *m_backdrop, *background)) {
        kLog.warn("failed to re-upload annotation backdrop");
      }
      m_backdrop->setFit(ImageFit::Stretch);
      const AnnotationRect canvasView = viewRect(m_view, m_canvasRect);
      m_backdrop->setSize(static_cast<float>(canvasView.width), static_cast<float>(canvasView.height));
      m_backdrop->setPosition(static_cast<float>(canvasView.x), static_cast<float>(canvasView.y));
      if (m_backgroundSurface != nullptr) {
        cairo_surface_destroy(m_backgroundSurface);
      }
      m_backgroundSurface = frozenToCairo(*background);
      clearBlurCache();
      m_committedNeedsFullRedraw = true;
      m_pendingActiveFullRedraw = true;
    }
    m_backgroundImage = background;
  }

  void AnnotationSurface::updateBackdropPreview(Renderer& renderer, const std::optional<ScreenshotBackdrop>& backdrop) {
    if (m_deviceWidth <= 0 || m_deviceHeight <= 0) {
      return;
    }
    const float maxRadius = static_cast<float>(std::min(m_deviceWidth, m_deviceHeight)) * 0.5F;
    const float radius = backdrop.has_value() ? std::clamp(static_cast<float>(backdrop->cornerRadius), 0.0F, maxRadius)
            / static_cast<float>(m_canvasScale)
            * static_cast<float>(m_view.zoom)
                                              : 0.0F;
    for (Image* layer : {m_backdrop, m_committedLayer, m_activeLayer}) {
      if (layer != nullptr) {
        layer->setRadius(radius);
      }
    }
    if (m_imageOutline != nullptr) {
      m_imageOutline->setVisible(!backdrop.has_value());
    }
    m_backdropPreview.update(
        renderer, backdrop, viewRect(m_view, m_canvasRect), m_deviceWidth, m_deviceHeight, m_canvasScale, m_scale
    );
  }

} // namespace capture
