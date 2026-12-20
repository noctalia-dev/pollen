#include "screenshot/annotate/output_surface.h"

#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/core/color.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "screenshot/annotate/blur.h"
#include "screenshot/annotate/export.h"
#include "screenshot/annotate/paint.h"
#include "screenshot/annotate/panels/panel_frame.h"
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

namespace screenshot::annotate {
  namespace {

    constexpr Logger kLog("annotate");

    constexpr float kCropDimOpacity = 0.65F;
    constexpr float kCropFrameWidth = 2.0F;
    constexpr float kImageSurroundAlpha = 0.85F;

    bool uploadBackground(Renderer& renderer, Image& image, const RgbaImage& background) {
      return image.setSourceRaw(
          renderer, background.rgba.data(), background.rgba.size(), background.width, background.height,
          background.width * 4, PixmapFormat::RGBA, false
      );
    }

  } // namespace

  OutputSurface::OutputSurface(
      WaylandConnection& wayland, RenderContext* renderContext, const WaylandOutput& output,
      std::function<void(OutputSurface&)> prepareFrame
  )
      : m_wayland(wayland), m_renderContext(renderContext), m_output(output.output) {
    auto config = LayerSurfaceConfig{
        .nameSpace = "pollen-annotate",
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

  OutputSurface::~OutputSurface() {
    if (m_renderContext != nullptr) {
      Renderer& renderer = m_surface->renderTarget().renderer();
      if (m_captureImage != nullptr) {
        m_captureImage->clear(renderer);
      }
      m_layers.release(renderer);
    }
    if (m_backgroundSurface != nullptr) {
      cairo_surface_destroy(m_backgroundSurface);
    }
    m_input.setSceneRoot(nullptr);
    m_animations.cancelAll();
  }

  bool OutputSurface::initialize() { return m_surface->initialize(m_output); }

  bool OutputSurface::dispatchPointer(const PointerEvent& event, bool onTarget, bool toolbarDragging) {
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

  void OutputSurface::sendKeyToFocusedInput(const KeyboardEvent& event) {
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

  void OutputSurface::releaseRaster(Renderer& renderer) {
    if (m_captureImage != nullptr) {
      m_captureImage->clear(renderer);
    }
    m_layers.release(renderer);
    if (m_backgroundSurface != nullptr) {
      cairo_surface_destroy(m_backgroundSurface);
      m_backgroundSurface = nullptr;
    }
    clearBlurCache();
  }

  Node& OutputSurface::beginScene(Renderer& renderer) {
    releaseRaster(renderer);
    m_canvas = nullptr;
    m_captureImage = nullptr;
    m_dimTop = m_dimBottom = m_dimLeft = m_dimRight = m_cropFrame = nullptr;
    toolbar = {};
    strokePanel = {};
    zoomPanel = {};
    capturePanel = {};
    m_backdropPreview.reset(renderer);
    backdropPanel = {};
    m_imageOutline = nullptr;

    m_scale = m_surface->effectiveBufferScale();
    m_sceneRoot = ui::node({
        .width = static_cast<float>(m_surface->width()),
        .height = static_cast<float>(m_surface->height()),
    });
    return *m_sceneRoot;
  }

  void OutputSurface::layoutCanvas(const RgbaImage* image, int backdropPadding) {
    const auto surfaceW = static_cast<double>(m_surface->width());
    const auto surfaceH = static_cast<double>(m_surface->height());

    if (image == nullptr) {
      m_canvasRect = AnnotationRect{.x = 0.0, .y = 0.0, .width = surfaceW, .height = surfaceH};
      m_canvasScale = std::max(0.1, static_cast<double>(m_scale));
      m_deviceWidth = static_cast<int>(m_surface->bufferWidthFor(m_surface->width()));
      m_deviceHeight = static_cast<int>(m_surface->bufferHeightFor(m_surface->height()));
      m_layers.setGeometry(m_deviceWidth, m_deviceHeight, m_canvasScale);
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
    m_layers.setGeometry(m_deviceWidth, m_deviceHeight, m_canvasScale);
    // A relayout keeps the user's zoom, but the pan must stay reachable in the new viewport.
    clampView();
  }

  std::unique_ptr<InputArea>
  OutputSurface::buildCanvas(Renderer& renderer, const RgbaImage* background, bool imageMode) {
    if (background != nullptr) {
      m_backgroundSurface = toCairoSurface(*background);
    }
    m_layers.setBackground(m_backgroundSurface);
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
      m_captureImage = static_cast<Image*>(canvas->addChild(std::move(backdrop)));
    }

    m_layers.attach(renderer, *canvas, canvasX, canvasY, canvasW, canvasH);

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

  void OutputSurface::finishScene(std::optional<AnnotationRect> crop, std::function<bool()> toolbarDragging) {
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

    m_layers.startScene();
    updateCropVisuals(crop);
  }

  bool OutputSurface::sceneCurrent() const {
    return m_sceneRoot != nullptr
        && static_cast<std::uint32_t>(std::round(m_sceneRoot->width())) == m_surface->width()
        && static_cast<std::uint32_t>(std::round(m_sceneRoot->height())) == m_surface->height()
        && std::abs(m_scale - m_surface->effectiveBufferScale()) <= 0.001F;
  }

  std::optional<AnnotationPoint> OutputSurface::placeToolbar(std::optional<AnnotationPoint> requested) {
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

  void OutputSurface::clampView() {
    m_view = clampViewPan(
        m_view, m_canvasRect, static_cast<double>(m_surface->width()), static_cast<double>(m_surface->height())
    );
  }

  void OutputSurface::setView(const ViewTransform& view, bool clampPan) {
    m_view = view;
    if (clampPan) {
      clampView();
    }
  }

  void OutputSurface::zoomAt(double anchorX, double anchorY, double factor) {
    m_view = zoomViewAt(m_view, m_canvasRect, anchorX, anchorY, factor);
    clampView();
  }

  void OutputSurface::beginPan(double surfaceX, double surfaceY) {
    m_panAnchor = AnnotationPoint{.x = surfaceX, .y = surfaceY};
    m_panStart = AnnotationPoint{.x = m_view.panX, .y = m_view.panY};
  }

  void OutputSurface::panTo(double surfaceX, double surfaceY) {
    m_view.panX = m_panStart.x + (surfaceX - m_panAnchor.x);
    m_view.panY = m_panStart.y + (surfaceY - m_panAnchor.y);
    clampView();
  }

  void OutputSurface::zoomByStep(double factor) {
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

  void OutputSurface::applyView(std::optional<AnnotationRect> crop) {
    const AnnotationRect v = viewRect(m_view, m_canvasRect);
    const auto x = static_cast<float>(v.x);
    const auto y = static_cast<float>(v.y);
    const auto width = static_cast<float>(v.width);
    const auto height = static_cast<float>(v.height);
    for (Image* layer : {m_captureImage, m_layers.committedNode(), m_layers.activeNode()}) {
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

  void OutputSurface::updateCropVisuals(std::optional<AnnotationRect> crop) {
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

  void OutputSurface::swapBackground(Renderer& renderer, const RgbaImage* background) {
    if (background == m_backgroundImage) {
      return;
    }
    if (background != nullptr && m_captureImage != nullptr) {
      m_captureImage->clear(renderer);
      if (!uploadBackground(renderer, *m_captureImage, *background)) {
        kLog.warn("failed to re-upload annotation backdrop");
      }
      m_captureImage->setFit(ImageFit::Stretch);
      const AnnotationRect canvasView = viewRect(m_view, m_canvasRect);
      m_captureImage->setSize(static_cast<float>(canvasView.width), static_cast<float>(canvasView.height));
      m_captureImage->setPosition(static_cast<float>(canvasView.x), static_cast<float>(canvasView.y));
      if (m_backgroundSurface != nullptr) {
        cairo_surface_destroy(m_backgroundSurface);
      }
      m_backgroundSurface = toCairoSurface(*background);
      m_layers.setBackground(m_backgroundSurface);
      clearBlurCache();
      m_layers.invalidateCommitted();
      m_layers.queueActiveRedraw(std::nullopt);
    }
    m_backgroundImage = background;
  }

  void OutputSurface::updateBackdropPreview(Renderer& renderer, const std::optional<Backdrop>& backdrop) {
    if (m_deviceWidth <= 0 || m_deviceHeight <= 0) {
      return;
    }
    const float maxRadius = static_cast<float>(std::min(m_deviceWidth, m_deviceHeight)) * 0.5F;
    const float radius = backdrop.has_value() ? std::clamp(static_cast<float>(backdrop->cornerRadius), 0.0F, maxRadius)
            / static_cast<float>(m_canvasScale)
            * static_cast<float>(m_view.zoom)
                                              : 0.0F;
    for (Image* layer : {m_captureImage, m_layers.committedNode(), m_layers.activeNode()}) {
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

} // namespace screenshot::annotate
