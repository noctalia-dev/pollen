#include "shell/screen_frame/screen_frame.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "ui/palette.h"
#include "wayland/wayland_connection.h"

// The empty surface owns the material. Only the compositor draws the perimeter.
ScreenFrame::Frame::Frame(WaylandConnection& wayland)
    : surface(
          wayland,
          {.nameSpace = "pollen-screen-frame",
           .layer = LayerShellLayer::Top,
           .anchor = LayerShellAnchor::Top | LayerShellAnchor::Left,
           .width = 1,
           .height = 1,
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

void ScreenFrame::onOutputChange() {
  if (m_config == nullptr) {
    return;
  }
  const auto& config = m_config->config().shell;
  const auto& frame = config.screenFrame;
  std::erase_if(m_frames, [this](const auto& entry) {
    return !entry.second.surface.isRunning() || !m_wayland->findOutputByWl(entry.first);
  });
  auto material = shell::sharedMaterial(config.material);
  material.radii.tl = static_cast<float>(frame.radius);
  for (const auto& output : m_wayland->outputs()) {
    if (!output.done || !output.output || !output.hasUsableGeometry()) {
      continue;
    }
    // Keep the surface while the frame is off. A new one would stack above the bars and paint over their widgets.
    auto [it, created] = m_frames.try_emplace(output.output, *m_wayland);
    auto& surface = it->second.surface;
    if (created && !surface.initialize(output.output)) {
      m_frames.erase(it);
      continue;
    }
    const auto thickness = pollen::desktop::config::resolveScreenFrameThickness(frame, output);
    if (thickness == 0) {
      surface.clearMaterial();
      continue;
    }
    // Allocate a buffer only once the frame is first used.
    surface.setRenderContext(m_renderContext);
    material.frame = static_cast<float>(thickness);
    surface.setMaterial(material);
  }
}

void ScreenFrame::requestRedraw() {
  for (auto& [output, frame] : m_frames) {
    frame.surface.requestRedraw();
  }
}
