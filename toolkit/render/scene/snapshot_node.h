#pragma once

#include "render/backend/render_backend.h"
#include "render/scene/custom_draw_node.h"

#include <memory>
#include <utility>

class SnapshotNode final : public CustomDrawNode {
public:
  SnapshotNode(std::unique_ptr<RenderFramebuffer> buffer, float scale) : m_buffer(std::move(buffer)) {
    setSize(static_cast<float>(m_buffer->width()) / scale, static_cast<float>(m_buffer->height()) / scale);
    setParticipatesInLayout(false);
    setHitTestVisible(false);
  }

  void draw(RenderBackend& backend, const CustomDrawContext& context) const override {
    // The RGBA glyph path samples premultiplied pixels. Framebuffer rows run bottom to top.
    backend.drawGlyph({
        .texture = m_buffer->colorTexture(),
        .surfaceWidth = context.surfaceWidth,
        .surfaceHeight = context.surfaceHeight,
        .width = context.width,
        .height = context.height,
        .v0 = 1.0F,
        .v1 = 0.0F,
        .opacity = context.opacity,
        .transform = context.transform,
    });
  }

private:
  void doInvalidateGpuResources(Renderer&) override { m_buffer->abandon(); }
  std::unique_ptr<RenderFramebuffer> m_buffer;
};
