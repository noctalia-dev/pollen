#include "app/page/page_popup.h"

#include "core/deferred_call.h"
#include "core/ui_phase.h"
#include "platform/desktop_integration.h"
#include "render/animation/animation_manager.h"
#include "render/render_context.h"
#include "ui/dialogs/dialog_chrome.h"
#include "ui/popup_chrome.h"
#include "ui/style.h"
#include "wayland/text_input_service.h"
#include "wayland/toplevel_surface.h"
#include "wayland/wayland_connection.h"
#include "xdg-shell-client-protocol.h"

#include <algorithm>
#include <cmath>

namespace {
  // Dialog width tiers (see DialogWidth) and the gap a dialog keeps to each window edge.
  constexpr float kDialogWidthSmall = 440.0F;
  constexpr float kDialogWidthMedium = 600.0F;
  constexpr float kDialogWidthLarge = 880.0F;
  constexpr float kDialogMargin = 32.0F;
} // namespace

PagePopup::PagePopup(
    PagePopupHost& host, WaylandConnection& connection, RenderContext& renderer, TextInputService& textInput,
    AnimationManager& animations
)
    : m_host(host), m_connection(connection), m_renderer(renderer), m_textInput(textInput), m_animations(animations) {}

void PagePopup::show(
    std::unique_ptr<Flex> root, ContextMenuControl* menu, LayoutRect anchor, float width, float height, bool alignLeft
) {
  close();
  open(
      std::move(root), menu,
      {.anchorX = static_cast<int>(anchor.x),
       .anchorY = static_cast<int>(anchor.y),
       .anchorWidth = std::max(1, static_cast<int>(anchor.width)),
       .anchorHeight = std::max(1, static_cast<int>(anchor.height)),
       .width = popup_chrome::extent(width),
       .height = popup_chrome::extent(height),
       .anchor = XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT,
       .gravity = alignLeft ? XDG_POSITIONER_GRAVITY_BOTTOM_LEFT : XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT,
       .constraintAdjustment = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X
           | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y
           | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y},
      PopupDismiss::OutsideClick
  );
}

void PagePopup::showDialog(std::unique_ptr<Flex> root, DialogWidth width, PopupDismiss dismissPolicy) {
  close();
  m_dialogTier = width;
  // Measure before creating the popup so the first configure already has the final size.
  UiPhaseScope phase(UiPhase::Layout);
  const auto config = dialogGeometry(*root);
  open(std::move(root), nullptr, config, dismissPolicy);
  if (!m_surface) {
    return;
  }
  m_dialogPosition.emplace(config.anchorX, config.anchorY);
  popup_chrome::setShadow(*m_surface, Style::scaledRadiusLg());
  m_dispatcher.setFocusChangeCallback([this](InputArea*, InputArea* focused) {
    m_host.popupFocusChanged(focused);
    requestLayout();
  });
  luciole::focusFirstDialogControl(m_dispatcher);
  m_surface->requestLayout();
}

void PagePopup::dismiss() {
  const auto generation = m_content.generation();
  const std::weak_ptr<int> lifetime = m_lifetime;
  DeferredCall::callLater([this, generation, lifetime] {
    if (!lifetime.expired() && generation == m_content.generation()) {
      close();
    }
  });
}

void PagePopup::close() {
  m_host.popupClosing();
  m_content.close();
  m_dispatcher.setSceneRoot(nullptr);
  m_dispatcher.setTextInputContext(nullptr, nullptr);
  if (m_surface != nullptr) {
    m_surface->setSceneRoot(nullptr);
  }
  m_dialogTier.reset();
  m_dialogPosition.reset();
  m_dialogResizePending = false;
  m_dispatcher.setFocusChangeCallback({});
  m_content.release();
  m_host.popupReleased();
  m_surface.reset();
  m_dismiss = PopupDismiss::OutsideClick;
  m_host.popupParentDispatcher().setTextInputContext(m_host.popupParent().wlSurface(), &m_textInput);
  m_host.popupParent().requestLayout();
}

bool PagePopup::owns(const wl_surface* surface) const { return m_surface && m_surface->wlSurface() == surface; }

void PagePopup::requestLayout() {
  if (m_surface) {
    m_surface->requestLayout();
  }
}

float PagePopup::dialogWidth(DialogWidth width) const {
  const float tier = width == DialogWidth::Small ? kDialogWidthSmall
      : width == DialogWidth::Medium             ? kDialogWidthMedium
                                                 : kDialogWidthLarge;
  return std::floor(
      std::max(1.0F, std::min(tier, static_cast<float>(m_host.popupParent().width()) - kDialogMargin * 2.0F))
  );
}

float PagePopup::maxHeight() const {
  const auto* output = m_connection.outputs().find(m_connection.outputForSurface(m_host.popupParent().wlSurface()));
  const auto height = output != nullptr && output->hasUsableGeometry()
      ? output->effectiveLogicalHeight()
      : static_cast<std::int32_t>(m_host.popupParent().height());
  return std::max(120.0F, static_cast<float>(height) - 32.0F);
}

std::uint32_t PagePopup::serial() const { return m_serial != 0 ? m_serial : m_connection.lastInputSerial(); }

void PagePopup::takeTextInput() {
  if (m_surface) {
    m_dispatcher.setTextInputContext(m_surface->wlSurface(), &m_textInput, true, m_host.popupParent().wlSurface());
  }
}

void PagePopup::parentConfigured() {
  if (m_surface && m_dialogTier) {
    m_dialogResizePending = true;
    m_surface->requestLayout();
  }
}

void PagePopup::outputChanged(wl_output* output) {
  if (m_surface && m_connection.outputForSurface(m_surface->wlSurface()) == output) {
    m_surface->onSurfaceOutputEnter(m_surface->wlSurface(), output);
  }
}

void PagePopup::open(
    std::unique_ptr<Flex> scene, ContextMenuControl* menu, PopupSurfaceConfig config, PopupDismiss dismissPolicy
) {
  m_host.popupParentDispatcher().setTextInputContext(nullptr, nullptr);
  m_host.popupOpening(menu);
  m_dismiss = dismissPolicy;
  m_content.open(std::move(scene));
  m_surface = std::make_unique<PopupSurface>(m_connection);
  m_surface->setRenderContext(&m_renderer);
  m_surface->setAnimationManager(&m_animations);
  m_surface->setDismissedCallback([this] { dismiss(); });
  m_content.root()->setAnimationManager(&m_animations);
  m_surface->setSceneRoot(m_content.root());
  m_dispatcher.setSceneRoot(m_content.root());
  m_dispatcher.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
    m_connection.extension<luciole::DesktopIntegration>().setCursorShape(serial, shape);
  });
  m_surface->setPrepareFrameCallback([this](bool, bool) { layout(); });
  m_surface->setConfigureCallback([this](std::uint32_t, std::uint32_t) {
    if (std::exchange(m_dialogResizePending, false)
        && m_dialogPosition
        && (m_surface->configuredX() != m_dialogPosition->first
            || m_surface->configuredY() != m_dialogPosition->second)) {
      // A parent resize can constrain the first position against its old geometry.
      // Retry the requested anchor once after receiving that configure.
      m_dialogPosition.reset();
    }
    m_surface->requestLayout();
  });
  config.serial = serial();
  config.grab = dismissPolicy == PopupDismiss::OutsideClick;
  if (!m_surface->initializeAsChild(
          m_host.popupParent().xdgSurface(), m_connection.outputForSurface(m_host.popupParent().wlSurface()), config
      )) {
    close();
  } else {
    takeTextInput();
  }
}

PopupSurfaceConfig PagePopup::dialogGeometry(Flex& content) {
  auto& renderer = (m_surface ? m_surface->renderTarget() : m_host.popupParent().renderTarget()).renderer();
  const float width = dialogWidth(m_host.dialogTier(*m_dialogTier));
  m_host.measuringDialog(width, width != content.width());
  LayoutConstraints constraints;
  constraints.setExactWidth(width);
  const auto windowWidth = static_cast<float>(m_host.popupParent().width());
  const auto windowHeight = static_cast<float>(m_host.popupParent().height());
  const auto height = popup_chrome::extent(
      std::min(content.measure(renderer, constraints).height, windowHeight - kDialogMargin * 2.0F)
  );
  return {
      .anchorX = static_cast<int>(std::round((windowWidth - width) * 0.5F)),
      .anchorY =
          static_cast<int>(std::round(std::max(kDialogMargin, (windowHeight - static_cast<float>(height)) * 0.5F))),
      .width = popup_chrome::extent(width),
      .height = height,
      .anchor = XDG_POSITIONER_ANCHOR_TOP_LEFT,
      .gravity = XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT,
      .constraintAdjustment =
          XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y,
  };
}

void PagePopup::layoutDialogFrame() {
  const auto config = dialogGeometry(*m_content.root());
  if (config.width != m_surface->width() || config.height != m_surface->height()) {
    // PopupSurface::resize invokes Surface::onConfigure synchronously, which would consume m_dialogResizePending
    // before the compositor's real configure arrives.
    const bool resizePending = std::exchange(m_dialogResizePending, false);
    (void)m_surface->resize(config.width, config.height, false);
    m_dialogResizePending = resizePending;
  }
  const std::pair position{config.anchorX, config.anchorY};
  if (m_dialogPosition != position) {
    m_dialogPosition = position;
    (void)m_surface->repositionAnchor(config, false);
  }
}

void PagePopup::layout() {
  if (m_surface == nullptr) {
    return;
  }
  UiPhaseScope phase(UiPhase::Layout);
  m_host.popupFrameStarting();
  // Resize before binding the surface: binding fetches Mesa's back buffer, and a wl_egl_window resize after that
  // only applies to the next frame, so this frame's old-size buffer would be shown stretched to the new size.
  if (m_dialogTier) {
    layoutDialogFrame();
  }
  if (!m_renderer.makeCurrent(m_surface->renderTarget())) {
    return;
  }
  m_host.arrangingPopup();
  m_content.root()->arrange(
      m_surface->renderTarget().renderer(),
      {0, 0, static_cast<float>(m_surface->width()), static_cast<float>(m_surface->height())}
  );
  m_host.popupArranged(m_surface->renderTarget().renderer());
}
