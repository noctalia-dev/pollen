#pragma once

#include "render/backend/render_extension.h"
#include "render/core/shader_program.h"

#include <GLES2/gl2.h>

struct Color;
struct CustomDrawContext;
struct TextureHandle;
namespace wallpaper::mosaic {
  struct Frame;
}

class WallpaperMosaicProgram final : public RenderExtension {
public:
  void destroy() override { m_program.destroy(); }
  void abandon() noexcept override { m_program.abandon(); }
  void begin(const CustomDrawContext& context, float focusX, float focusY, float pitch, float offset, float viewport);
  void
  draw(const wallpaper::mosaic::Frame& frame, float emphasis, const Color& overlay, const TextureHandle& texture) const;

private:
  ShaderProgram m_program;
  GLint m_position = -1;
  GLint m_surface = -1;
  GLint m_transform = -1;
  GLint m_accent = -1;
  GLint m_base = -1;
  GLint m_shape = -1;
  GLint m_cell = -1;
  GLint m_image = -1;
  GLint m_cover = -1;
  GLint m_focus = -1;
  GLint m_viewport = -1;
  GLint m_overlay = -1;
  GLint m_opacity = -1;
  float m_opacityScale = 1.0F;
};
