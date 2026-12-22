#include "shell/screen_frame/screen_frame.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "ui/palette.h"
#include "wayland/wayland_connection.h"

// The empty surface owns the material. Only the compositor draws the perimeter.
ScreenFrame::Frame::Frame(WaylandConnection& wayland, RenderContext* renderContext)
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
  surface.setRenderContext(renderContext);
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
  if (frame.thickness == 0 && frame.monitorOverrides.empty()) {
    m_frames.clear();
    return;
  }
  std::erase_if(m_frames, [this](const auto& entry) {
    return !entry.second.surface.isRunning() || !m_wayland->findOutputByWl(entry.first);
  });
  auto material = shell::sharedMaterial(config.material);
  material.radii.tl = static_cast<float>(frame.radius);
  for (const auto& output : m_wayland->outputs()) {
    const auto thickness = output.done && output.output && output.hasUsableGeometry()
        ? pollen::desktop::config::resolveScreenFrameThickness(frame, output)
        : 0;
    if (thickness == 0) {
      m_frames.erase(output.output);
      continue;
    }
    auto [it, created] = m_frames.try_emplace(output.output, *m_wayland, m_renderContext);
    auto& surface = it->second.surface;
    if (created && !surface.initialize(output.output)) {
      m_frames.erase(it);
      continue;
    }
    material.frame = static_cast<float>(thickness);
    surface.setMaterial(material);
  }
}

void ScreenFrame::requestRedraw() {
  for (auto& [output, frame] : m_frames) {
    frame.surface.requestRedraw();
  }
}
