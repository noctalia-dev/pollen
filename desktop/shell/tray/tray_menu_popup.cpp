#include "shell/tray/tray_menu_popup.h"

#include "config/config_service.h"
#include "core/ui_phase.h"
#include "render/render_context.h"
#include "shell/panel/panel_surface_style.h"
#include "shell/wayland/layer_shell.h"
#include "ui/builders.h"
#include "ui/popup_chrome.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"
#include "xdg-shell-client-protocol.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

  constexpr float kMenuWidth = 246.0F;
  constexpr std::size_t kVisibleItems = 20;

  constexpr std::uint32_t kPopupConstraintAdjust = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X
      | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y
      | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X
      | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y;

  bool hasToggleEntries(const std::vector<ContextMenuControlEntry>& entries) {
    return std::ranges::any_of(entries, [](const ContextMenuControlEntry& entry) {
      return !entry.separator && entry.hasToggle();
    });
  }

} // namespace

TrayMenuPopup::TrayMenuPopup(
    WaylandConnection& wayland, RenderContext& renderContext, ConfigService* config, wl_output* output,
    std::vector<ContextMenuControlEntry> entries, TrayMenuPopupCallbacks callbacks
)
    : m_wayland(wayland), m_renderContext(renderContext), m_config(config), m_output(output),
      m_entries(std::move(entries)), m_callbacks(std::move(callbacks)),
      m_surface(std::make_unique<PopupSurface>(wayland)) {
  m_surface->setRenderContext(&m_renderContext);
  m_surface->setConfigureCallback([this](std::uint32_t /*width*/, std::uint32_t /*height*/) {
    m_surface->requestLayout();
  });
  m_surface->setPrepareFrameCallback([this](bool /*needsUpdate*/, bool needsLayout) { prepareFrame(needsLayout); });
  m_surface->setDismissedCallback(m_callbacks.onDismissed);
}

TrayMenuPopup::~TrayMenuPopup() {
  *m_alive = false;
  m_inputDispatcher.setSceneRoot(nullptr);
}

bool TrayMenuPopup::openOnLayer(
    zwlr_layer_surface_v1* parent, PopupSurfaceConfig placement, ContextSubmenuDirection submenuDirection
) {
  m_submenuDirection = submenuDirection;
  applySizeAndGrab(placement);
  return m_surface->initialize(LayerShell::popupAttach(parent), m_output, placement);
}

bool TrayMenuPopup::openBesideRow(const TrayMenuPopup& parent, float rowCenterY) {
  const auto parentWidth = static_cast<std::int32_t>(parent.m_surface->width());
  const auto parentX = parent.m_surface->configuredX();
  const float scale = contentScale();
  const float rowHeight = ContextMenuControl::kCompactItemHeight * scale;
  const auto rowTop = static_cast<std::int32_t>(std::lround(rowCenterY - rowHeight * 0.5F));
  const auto rowH = std::max(1, static_cast<std::int32_t>(std::lround(rowHeight)));
  const auto subGap = std::max(1, static_cast<std::int32_t>(std::lround(4.0F * scale)));
  const auto submenuWidth = static_cast<std::int32_t>(desiredWidth());

  const auto* wlOutput = m_wayland.outputs().find(m_output);
  const std::int32_t outputWidth =
      (wlOutput != nullptr && wlOutput->effectiveLogicalWidth() > 0) ? wlOutput->effectiveLogicalWidth() : submenuWidth;

  bool isRight = parent.m_submenuDirection == ContextSubmenuDirection::Right;
  const std::int32_t submenuExtent = submenuWidth + subGap;
  if (isRight) {
    if (parentX + parentWidth + submenuExtent > outputWidth) {
      isRight = false;
    }
  } else {
    if (parentX - submenuExtent < 0) {
      isRight = true;
    }
  }
  m_submenuDirection = isRight ? ContextSubmenuDirection::Right : ContextSubmenuDirection::Left;

  // Put the gap in the anchor rectangle so flip_x preserves it on either side.
  auto placement = PopupSurfaceConfig{
      .anchorX = -subGap,
      .anchorY = rowTop,
      .anchorWidth = parentWidth + 2 * subGap,
      .anchorHeight = rowH,
      .anchor = isRight ? XDG_POSITIONER_ANCHOR_TOP_RIGHT : XDG_POSITIONER_ANCHOR_TOP_LEFT,
      .gravity = isRight ? XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT : XDG_POSITIONER_GRAVITY_BOTTOM_LEFT,
      .serial = m_wayland.lastInputSerial(),
  };
  applySizeAndGrab(placement);
  return m_surface->initializeAsChild(parent.m_surface->xdgSurface(), m_output, placement);
}

void TrayMenuPopup::setEntries(std::vector<ContextMenuControlEntry> entries) {
  m_entries = std::move(entries);
  m_surface->requestLayout();
}

bool TrayMenuPopup::sizeMatchesEntries() const {
  return m_surface->width() == desiredWidth() && m_surface->height() == desiredHeight();
}

void TrayMenuPopup::resizeToEntries() {
  if (!m_surface->resize(desiredWidth(), desiredHeight())) {
    m_surface->requestLayout();
  }
}

void TrayMenuPopup::requestLayout() { m_surface->requestLayout(); }

bool TrayMenuPopup::receives(const PointerEvent& event) const noexcept {
  return ownsSurface(event.surface) || m_pointerInside;
}

bool TrayMenuPopup::onPointerEvent(const PointerEvent& event) {
  const bool onSurface = ownsSurface(event.surface);
  const auto x = static_cast<float>(event.sx);
  const auto y = static_cast<float>(event.sy);
  const std::shared_ptr<bool> alive = m_alive;
  bool consumed = false;

  if (event.type == PointerEvent::Type::Leave) {
    if (onSurface) {
      m_pointerInside = false;
      m_inputDispatcher.pointerLeave();
    }
  } else if (receives(event)) {
    if (onSurface) {
      m_pointerInside = true;
    }
    switch (event.type) {
    case PointerEvent::Type::Enter:
      if (onSurface) {
        m_inputDispatcher.pointerEnter(x, y, event.serial);
      }
      break;
    case PointerEvent::Type::Leave:
      break;
    case PointerEvent::Type::Motion:
      m_inputDispatcher.pointerMotion(x, y, 0);
      consumed = true;
      break;
    case PointerEvent::Type::Button:
      m_inputDispatcher.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
      consumed = true;
      break;
    case PointerEvent::Type::Axis:
      consumed = m_inputDispatcher.pointerAxis(
          x, y, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines
      );
      break;
    }
  }

  if (!*alive) {
    return consumed;
  }
  if (m_sceneRoot != nullptr) {
    if (m_sceneRoot->layoutDirty()) {
      m_surface->requestLayout();
    } else if (m_sceneRoot->paintDirty()) {
      m_surface->requestRedraw();
    }
  }
  return consumed;
}

bool TrayMenuPopup::ownsSurface(wl_surface* surface) const noexcept {
  return surface != nullptr && m_surface->wlSurface() == surface;
}

// Follows ui_scale like panels, not the bar's widget scale.
float TrayMenuPopup::contentScale() const noexcept { return shell::panel_surface::contentScale(m_config); }

std::uint32_t TrayMenuPopup::desiredWidth() const { return popup_chrome::extent(kMenuWidth * contentScale()); }

std::uint32_t TrayMenuPopup::desiredHeight() const {
  const std::size_t visible = std::clamp<std::size_t>(m_entries.size(), 1, kVisibleItems);
  return static_cast<std::uint32_t>(std::ceil(ContextMenuControl::preferredHeight(m_entries, visible, contentScale())));
}

void TrayMenuPopup::applySizeAndGrab(PopupSurfaceConfig& config) const {
  config.width = desiredWidth();
  config.height = desiredHeight();
  config.constraintAdjustment = kPopupConstraintAdjust;
  config.grab = true;
}

void TrayMenuPopup::prepareFrame(bool needsLayout) {
  const auto width = m_surface->width();
  const auto height = m_surface->height();
  if (width == 0 || height == 0) {
    return;
  }

  m_renderContext.makeCurrent(m_surface->renderTarget());

  const bool needsSceneBuild = m_sceneRoot == nullptr
      || static_cast<std::uint32_t>(std::round(m_sceneRoot->width())) != width
      || static_cast<std::uint32_t>(std::round(m_sceneRoot->height())) != height;
  if (needsSceneBuild || needsLayout) {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    buildScene(width, height);
  }
}

void TrayMenuPopup::buildScene(std::uint32_t width, std::uint32_t height) {
  uiAssertNotRendering("TrayMenuPopup::buildScene");
  const auto w = static_cast<float>(width);
  const auto h = static_cast<float>(height);
  const float scale = contentScale();

  m_sceneRoot = ui::node({});
  m_sceneRoot->setSize(w, h);
  popup_chrome::setShadow(*m_surface, Style::scaledRadiusLg(scale));
  popup_chrome::addCardBackground(*m_sceneRoot, scale);

  auto scrollView = ui::scrollView({
      .state = &m_scrollState,
      .contentScale = scale,
      .scrollbarVisible = true,
      .viewportPaddingH = 0.0F,
      .viewportPaddingV = 0.0F,
      .radius = 0.0F,
      .width = w,
      .height = h,
      .configure = [scale](ScrollView& view) {
        view.clearFill();
        view.clearBorder();
        view.setScrollbarInsetV(Style::scaledRadiusLg(scale));
      },
  });

  auto menu = std::make_unique<ContextMenuControl>();
  menu->setReserveToggleSpace(hasToggleEntries(m_entries));
  menu->setContentScale(scale);
  menu->setMenuWidth(std::max(1.0F, w));
  menu->setMaxVisible(m_entries.size()); // Always lay out all entries for scrolling
  menu->setSubmenuDirection(m_submenuDirection);
  menu->setEntries(m_entries);
  menu->setRedrawCallback([this] { m_surface->requestRedraw(); });
  menu->setOnActivate(m_callbacks.onActivate);
  menu->setOnSubmenuOpen(m_callbacks.onSubmenuOpen);
  scrollView->content()->addChild(std::move(menu));
  scrollView->layout(m_surface->renderTarget().renderer());
  m_sceneRoot->addChild(std::move(scrollView));

  m_inputDispatcher.setSceneRoot(m_sceneRoot.get());
  m_inputDispatcher.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
    m_wayland.setCursorShape(serial, shape);
  });
  m_surface->setSceneRoot(m_sceneRoot.get());
}
