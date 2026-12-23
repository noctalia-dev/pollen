#include "shell/notification/surfaces.h"

#include "config/config_service.h"
#include "config/config_types.h"
#include "shell/wayland/layer_surface.h"
#include "umbriel/compositor_platform.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace {

  std::uint32_t anchorForPosition(std::string_view position) {
    if (position.ends_with("_left")) {
      return LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left;
    }
    if (position.ends_with("_center")) {
      return LayerShellAnchor::Top | LayerShellAnchor::Bottom;
    }
    return LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Right;
  }

  bool isUsableOutput(const WaylandOutput& output) {
    return output.done && output.output != nullptr && output.hasUsableGeometry();
  }

} // namespace

ToastSurfaces::ToastSurfaces(
    WaylandConnection& wayland, CompositorPlatform& platform, ConfigService& config, RenderContext& renderContext,
    ToastCardBuilder& cards, ToastSurface::Callbacks callbacks
)
    : m_wayland(wayland), m_platform(platform), m_config(config), m_renderContext(renderContext), m_cards(cards),
      m_callbacks(std::move(callbacks)) {}

void ToastSurfaces::updateFocus() {
  m_followsFocus = m_config.config().notification.followFocusedOutput;
  m_focusedOutput = m_followsFocus ? m_platform.preferredInteractiveOutput() : nullptr;
}

bool ToastSurfaces::isUsable(wl_output* output) const {
  const WaylandOutput* found = output != nullptr ? m_wayland.findOutputByWl(output) : nullptr;
  return found != nullptr && isUsableOutput(*found);
}

bool ToastSurfaces::isSelected(const WaylandOutput& output) const {
  if (m_followsFocus) {
    return output.output == m_focusedOutput || std::ranges::contains(m_targets, output.output);
  }
  const auto& monitors = m_config.config().notification.monitors;
  return monitors.empty() || std::ranges::any_of(monitors, [&output](const std::string& match) {
           return outputMatchesSelector(match, output);
         });
}

void ToastSurfaces::sync(std::vector<wl_output*> targets) {
  m_targets = std::move(targets);
  const auto& notification = m_config.config().notification;
  const ToastStyle style(m_config.config());
  const std::string position(toastPosition(notification));
  const auto monitors = m_followsFocus ? std::vector<std::string>{} : notification.monitors;
  if (position != m_lastPosition || monitors != m_lastMonitorSelectors) {
    clear();
  }
  m_lastPosition = position;
  m_lastMonitorSelectors = monitors;

  // Monitor selection is a filter, not a binding: if none of the configured monitors are
  // currently connected (e.g. an external display was undocked), fall back to every available
  // output so notifications never silently disappear. Targeting is restored automatically when a
  // configured monitor reconnects.
  const bool anyConfiguredPresent =
      monitors.empty() || std::ranges::any_of(m_wayland.outputs(), [this](const WaylandOutput& output) {
        return isUsableOutput(output) && isSelected(output);
      });
  const auto showsToasts = [&](const WaylandOutput& output) {
    return isUsableOutput(output) && (!anyConfiguredPresent || isSelected(output));
  };
  std::erase_if(m_surfaces, [&](const auto& surface) {
    const auto* output = m_wayland.findOutputByWl(surface->output());
    return output == nullptr || !showsToasts(*output);
  });

  const std::uint32_t width = style.surfaceWidth();
  const std::int32_t verticalMargin = std::max(0, notification.offsetY);
  const std::int32_t sideMargin = position.ends_with("_center") ? 0 : style.sideMargin;
  for (const auto& output : m_wayland.outputs()) {
    if (!showsToasts(output)) {
      continue;
    }

    const auto existing = std::ranges::find(m_surfaces, output.output, [](const auto& s) { return s->output(); });
    if (existing != m_surfaces.end()) {
      auto& layer = (*existing)->layer();
      if (layer.marginTop() != verticalMargin
          || layer.marginRight() != sideMargin
          || layer.marginBottom() != verticalMargin
          || layer.marginLeft() != sideMargin) {
        layer.setMargins(verticalMargin, sideMargin, verticalMargin, sideMargin);
      }
      if (layer.width() != width) {
        // Height 0 is only valid with top+bottom anchors; preserve current height otherwise.
        layer.requestSize(width, 0);
      }
      continue;
    }

    auto surface = std::make_unique<ToastSurface>(m_wayland, m_renderContext, m_config, m_cards, m_callbacks);
    if (surface->initialize(
            output,
            {
                .nameSpace = "pollen-notification",
                .layer = LayerShellLayer::Overlay,
                .anchor = anchorForPosition(position),
                .width = width,
                .height = 0,
                .exclusiveZone = 0,
                .marginTop = verticalMargin,
                .marginRight = sideMargin,
                .marginBottom = verticalMargin,
                .marginLeft = sideMargin,
                .keyboard = LayerShellKeyboard::None,
                .defaultWidth = width,
                .defaultHeight = expectedHeight(output),
                .alphaBlur = true,
            }
        )) {
      m_surfaces.push_back(std::move(surface));
    }
  }
}

void ToastSurfaces::clear() {
  for (const auto& surface : m_surfaces) {
    surface->shutDown();
  }
  m_surfaces.clear();
}

std::uint32_t ToastSurfaces::expectedHeight(const WaylandOutput& output) const {
  const std::int32_t margins = std::max(0, m_config.config().notification.offsetY) * 2;
  return static_cast<std::uint32_t>(std::max(1, output.effectiveLogicalHeight() - margins));
}

float ToastSurfaces::placementBottom(wl_output* target) const {
  std::uint32_t height = 0;
  for (const auto& surface : m_surfaces) {
    if (target == nullptr || surface->output() == target) {
      height = std::max(height, surface->layer().height());
    }
  }
  const ToastStyle style(m_config.config());
  if (height == 0) {
    // No surface has a size yet.
    for (const auto& output : m_wayland.outputs()) {
      if (isUsableOutput(output) && isSelected(output) && (target == nullptr || output.output == target)) {
        height = std::max(height, expectedHeight(output));
      }
    }
  }
  return style.layoutBottom(static_cast<float>(height > 0 ? height : style.fallbackSurfaceHeight()));
}

float ToastSurfaces::renderScale() const {
  for (const auto& surface : m_surfaces) {
    if (const WaylandOutput* output = m_wayland.findOutputByWl(surface->output()); output != nullptr) {
      return output->configuredScale();
    }
  }
  return 1.0F;
}

bool ToastSurfaces::onPointerEvent(const PointerEvent& event) {
  if (event.type == PointerEvent::Type::Button && event.pressed) {
    for (const auto& surface : m_surfaces) {
      surface->clearReplyFocusOnPress(event);
    }
  }
  bool consumed = false;
  for (const auto& surface : m_surfaces) {
    consumed = surface->onPointerEvent(event) || consumed;
  }
  return consumed;
}

bool ToastSurfaces::onKeyboardEvent(const KeyboardEvent& event) {
  wl_surface* const focused = m_wayland.lastKeyboardSurface();
  if (focused == nullptr) {
    return false;
  }
  const auto it =
      std::ranges::find(m_surfaces, focused, [](const auto& surface) { return surface->layer().wlSurface(); });
  return it != m_surfaces.end() && (*it)->onKeyboardEvent(event);
}
