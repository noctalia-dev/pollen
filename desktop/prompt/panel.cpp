#include "prompt/panel.h"

#include "pollen-desktop-ipc/fonts.h"
#include "render/text/font_family.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace pollen::desktop::prompt {
  Panel::Panel(WaylandConnection& connection, LayerSurfaceConfig config)
      : m_connection(connection), m_surface(connection, std::move(config)) {
    m_shared.initialize(connection.display());
    m_render.initialize(m_shared);
    m_render.setTextBaseDirection(Style::rtl());
    m_render.setTextScale(static_cast<float>(text::pixelsFromPoints(ipc::fonts::defaultSize)) / Style::fontSizeBody);
  }

  void Panel::show(std::unique_ptr<Flex> root, InputArea* focus, std::uint32_t fitWidth) {
    m_root = std::move(root);
    m_root->setAnimationManager(&m_animations);
    if (fitWidth) {
      LayoutConstraints constraints;
      constraints.setExactWidth(static_cast<float>(fitWidth));
      const auto height = m_root->measure(m_initialRenderer, constraints).height;
      m_surface.setAnchorAndSize(0, fitWidth, static_cast<std::uint32_t>(std::ceil(height)));
    }
    m_surface.setRenderContext(&m_render);
    m_surface.setAnimationManager(&m_animations);
    m_surface.setSceneRoot(m_root.get());
    m_surface.setConfigureCallback([this](auto, auto) { m_surface.requestLayout(); });
    m_surface.setPrepareFrameCallback([this, fitWidth](bool, bool) {
      if (m_render.makeCurrent(m_surface.renderTarget())) {
        auto material = shell::sharedMaterial({.outlineWidth = Style::borderWidth});
        material.detached = true;
        material.width = static_cast<float>(m_surface.width());
        material.height = static_cast<float>(m_surface.height());
        material.radii = Style::scaledRadiusXl();
        m_surface.setMaterial(material);
        auto& renderer = m_surface.renderTarget().renderer();
        if (fitWidth) {
          LayoutConstraints constraints;
          constraints.setExactWidth(material.width);
          const auto height = static_cast<std::uint32_t>(std::ceil(m_root->measure(renderer, constraints).height));
          if (height != m_surface.height()) {
            m_surface.requestSize(m_surface.width(), height);
          }
        }
        m_root->arrange(renderer, {.width = material.width, .height = material.height});
      }
    });
    m_surface.setClosedCallback([this] { close(); });
    if (!m_surface.initialize(nullptr)) {
      throw std::runtime_error("Cannot open prompt");
    }
    m_input.setSceneRoot(m_root.get());
    m_input.setFocus(focus);
    m_input.setCursorShapeCallback([this](auto serial, auto shape) { m_connection.setCursorShape(serial, shape); });
    m_connection.setPointerEventCallback([this](const auto& event) { pointer(event); });
    m_connection.setKeyboardEventCallback([this](const auto& event) { keyboard(event); });
  }

  Panel::~Panel() {
    m_connection.setKeyboardEventCallback({});
    m_connection.setPointerEventCallback({});
    m_input.setSceneRoot(nullptr);
    m_surface.setSceneRoot(nullptr);
    m_root.reset();
  }

  void Panel::pointer(const PointerEvent& event) {
    if (event.surface != m_surface.wlSurface()) {
      return;
    }
    const auto x = static_cast<float>(event.sx), y = static_cast<float>(event.sy);
    switch (event.type) {
    case PointerEvent::Type::Enter:
      m_input.pointerEnter(x, y, event.serial);
      break;
    case PointerEvent::Type::Leave:
      m_input.pointerLeave();
      break;
    case PointerEvent::Type::Motion:
      m_input.pointerMotion(x, y, event.serial);
      break;
    case PointerEvent::Type::Button:
      m_input.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
      break;
    case PointerEvent::Type::Axis:
      m_input.pointerAxis(
          x, y, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines,
          event.axisGestureSerial
      );
      break;
    }
  }

} // namespace pollen::desktop::prompt
