#include "shell/screen_frame/screen_frame.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "cursor-shape-v1-client-protocol.h"
#include "shell/wayland/layer_config.h"
#include "ui/palette.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <linux/input-event-codes.h>

namespace {
  bool isVertical(std::uint32_t anchor) {
    return (anchor & LayerShellAnchor::Top) != 0 && (anchor & LayerShellAnchor::Bottom) != 0;
  }
} // namespace

// The surfaces are empty and only take the pointer. The last one owns the material the compositor draws: a frame
// surface stacked between the material and the bars would keep them from sharing one backing.
ScreenFrame::Frame::Frame(WaylandConnection& wayland)
    : edges{
          Edge(wayland, LayerShellAnchor::Top | LayerShellAnchor::Left | LayerShellAnchor::Right),
          Edge(wayland, LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right),
          Edge(wayland, LayerShellAnchor::Left | LayerShellAnchor::Top | LayerShellAnchor::Bottom),
          Edge(wayland, LayerShellAnchor::Right | LayerShellAnchor::Top | LayerShellAnchor::Bottom),
      } {}

ScreenFrame::Edge::Edge(WaylandConnection& wayland, std::uint32_t anchor)
    : surface(
          wayland,
          {.nameSpace = "pollen-screen-frame",
           .layer = LayerShellLayer::Top,
           .anchor = anchor,
           .width = isVertical(anchor) ? 1U : 0U,
           .height = isVertical(anchor) ? 0U : 1U,
           .exclusiveZone = -1,
           .keyboard = LayerShellKeyboard::None,
           .defaultWidth = 1,
           .defaultHeight = 1}
      ) {
  surface.setClickThrough(true);
  surface.setSceneRoot(&root);
  surface.setConfigureCallback([this](std::uint32_t width, std::uint32_t height) {
    root.setFrameSize(static_cast<float>(width), static_cast<float>(height));
  });
}

void ScreenFrame::initialize(WaylandConnection& wayland, ConfigService* config, RenderContext* renderContext) {
  m_wayland = &wayland;
  m_config = config;
  m_renderContext = renderContext;
  m_paletteConn = paletteChanged().connect([this] {
    if (!m_frames.empty()) {
      onOutputChange();
    }
  });
}

void ScreenFrame::onConfigReload() {
  if (m_config->lastChange().shell) {
    onOutputChange();
  }
}

void ScreenFrame::setDesktopEditing(bool editing) {
  if (m_desktopEditing == editing) {
    if (!editing) {
      return;
    }
    // Re-enter Overlay above newly mapped editor surfaces.
    for (auto& [output, frame] : m_frames) {
      for (auto& edge : frame.edges) {
        edge.surface.setLayer(LayerShellLayer::Top);
      }
    }
  }
  m_desktopEditing = editing;
  onOutputChange();
}

void ScreenFrame::onOutputChange() {
  if (m_config == nullptr) {
    return;
  }
  const auto& config = m_config->config().shell;
  const auto& frame = config.screenFrame;
  std::erase_if(m_frames, [this](const auto& entry) {
    return !m_wayland->outputs().find(entry.first)
        || std::ranges::any_of(entry.second.edges, [](const Edge& edge) { return !edge.surface.isRunning(); });
  });
  auto material = shell::sharedMaterial(config.material);
  material.radii.tl = static_cast<float>(frame.radius);
  for (const auto& output : m_wayland->outputs()) {
    if (!output.done || !output.output || !output.hasUsableGeometry()) {
      continue;
    }
    const auto thickness = pollen::desktop::config::resolveScreenFrameThickness(frame, output);
    // Keep the surfaces while the frame is off. New ones would stack above the bars and take their clicks.
    auto [it, created] = m_frames.try_emplace(output.output, *m_wayland);
    auto& edges = it->second.edges;
    if (created && !std::ranges::all_of(edges, [&](Edge& edge) { return edge.surface.initialize(output.output); })) {
      m_frames.erase(it);
      continue;
    }
    for (auto& [root, surface] : edges) {
      surface.setClickThrough(m_desktopEditing || thickness == 0);
      surface.setLayer(m_desktopEditing ? LayerShellLayer::Overlay : LayerShellLayer::Top);
      if (thickness > 0) {
        const bool vertical = isVertical(surface.anchor());
        const auto size = static_cast<std::uint32_t>(thickness);
        surface.setAnchorAndSize(surface.anchor(), vertical ? size : 0, vertical ? 0 : size);
        // Allocate a buffer only once the frame is first used.
        surface.setRenderContext(m_renderContext);
      }
    }
    if (thickness == 0) {
      edges.back().surface.clearMaterial();
      continue;
    }
    material.frame = static_cast<float>(thickness);
    edges.back().surface.setMaterial(material);
  }
}

bool ScreenFrame::onPointerEvent(const PointerEvent& event) {
  const auto* target =
      event.surface != nullptr || m_wayland == nullptr ? event.surface : m_wayland->lastPointerSurface();
  if (target == nullptr) {
    return false;
  }
  for (auto& [output, frame] : m_frames) {
    auto* const edge = std::ranges::find(frame.edges, target, [](const Edge& e) { return e.surface.wlSurface(); });
    if (edge == frame.edges.end()) {
      continue;
    }
    if (event.type == PointerEvent::Type::Enter) {
      m_wayland->setCursorShape(event.serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    } else if (event.type == PointerEvent::Type::Button && event.pressed && event.button == BTN_RIGHT) {
      if (const auto* info = m_wayland->outputs().find(output)) {
        auto x = static_cast<float>(event.sx);
        auto y = static_cast<float>(event.sy);
        if (edge == frame.edges.begin() + 1) {
          y += static_cast<float>(info->effectiveLogicalHeight()) - static_cast<float>(edge->surface.height());
        } else if (edge == frame.edges.begin() + 3) {
          x += static_cast<float>(info->effectiveLogicalWidth()) - static_cast<float>(edge->surface.width());
        }
        m_rightClickCallback(output, x, y);
      }
    }
    return true;
  }
  return false;
}

void ScreenFrame::requestRedraw() {
  for (auto& [output, frame] : m_frames) {
    for (auto& edge : frame.edges) {
      edge.surface.requestRedraw();
    }
  }
}
