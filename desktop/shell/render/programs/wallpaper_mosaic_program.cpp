#include "shell/render/programs/wallpaper_mosaic_program.h"

#include "render/core/texture_handle.h"
#include "render/scene/custom_draw_node.h"
#include "shell/wallpaper/panel/wallpaper_mosaic_layout.h"
#include "ui/palette.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace {
  constexpr float kPhotoZoom = 1.14F;
  constexpr char kVertex[] = R"(
precision highp float;
attribute vec2 a_position;
uniform vec2 u_surface;
uniform mat3 u_transform;
uniform vec4 u_cell;
uniform vec3 u_focus;
uniform vec3 u_shape;
varying vec2 v_point;
void main() {
    // Include the lifted rim and its antialiased edge.
    v_point = a_position * (vec2(0.5, u_shape.y) + 0.045);
    vec2 local = u_cell.xy + v_point * u_cell.w;
    vec2 pixel = (u_transform * vec3(local, 1.0)).xy / u_surface;
    gl_Position = vec4(pixel.x * 2.0 - 1.0, 1.0 - pixel.y * 2.0, 0.0, 1.0);
}
)";

  constexpr char kFragment[] = R"(
#extension GL_OES_standard_derivatives : require
precision highp float;
varying vec2 v_point;
uniform vec3 u_accent;
uniform vec3 u_base;
uniform vec3 u_focus;
uniform vec3 u_shape;
uniform vec4 u_cell;
uniform vec4 u_overlay;
uniform vec2 u_viewport;
uniform sampler2D u_image;
uniform vec2 u_cover;
uniform float u_opacity;

const float rounding = 0.048;

float roundedMax(float a, float b) {
    float delta = max(0.0, rounding - abs(a - b));
    return max(a, b) + delta * delta / (4.0 * rounding);
}

void main() {
    // The seams stay fixed as the photos grow. All cells sample the same
    // gradient in gallery coordinates, including where three cells meet.
    vec2 point = u_cell.xy + v_point * u_cell.w;
    float proximity = length(point - u_focus.xy) / u_focus.z;
    float light = 1.0 - smoothstep(0.52, 1.32, proximity);
    vec3 seam = mix(u_base, u_accent, light);

    vec2 p = abs(v_point);
    float diagonal = dot(p, vec2(0.5, u_shape.x));
    float edge = roundedMax(roundedMax(diagonal, diagonal - p.x), p.x) - 0.5;
    float aa = max(fwidth(edge), 0.0001);
    float lift = (u_cell.z - 1.0) * (0.5 - u_shape.z);
    float inside = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, edge + u_shape.z - lift);

    // At a vertex roundedMax retreats by rounding / 4. Extend the rim
    // that far so the junction is filled, even between three idle cells.
    float rim = rounding * 0.25 + 0.42 * lift;
    float alpha = 1.0 - smoothstep(0.0, aa, edge - rim);
    vec2 uv = 0.5 + v_point * u_cover;
    vec4 texel = u_cover.x > 0.0 ? texture2D(u_image, uv) : vec4(0.0);
    vec3 photo = texel.rgb + u_base * (1.0 - texel.a);
    photo = mix(photo, u_overlay.rgb, u_overlay.a);
    // Let a little light fall on the bevel next to a bright seam.
    float glow = light * (1.0 - smoothstep(0.0, 0.065, lift - u_shape.z - edge));
    photo = mix(photo, u_accent, 0.15 * glow);
    vec3 color = mix(seam, photo, inside);
    float margin = min(point.y - u_viewport.x, u_viewport.y - point.y);
    alpha *= u_opacity * smoothstep(0.0, 0.105 * u_focus.z, margin);
    gl_FragColor = vec4(color * alpha, alpha);
}
)";
} // namespace

void WallpaperMosaicProgram::begin(
    const CustomDrawContext& context, float focusX, float focusY, float pitch, float offset, float viewport
) {
  if (!m_program.isValid()) {
    m_program.create(kVertex, kFragment);
    m_position = glGetAttribLocation(m_program.id(), "a_position");
    m_surface = glGetUniformLocation(m_program.id(), "u_surface");
    m_transform = glGetUniformLocation(m_program.id(), "u_transform");
    m_accent = glGetUniformLocation(m_program.id(), "u_accent");
    m_base = glGetUniformLocation(m_program.id(), "u_base");
    m_shape = glGetUniformLocation(m_program.id(), "u_shape");
    m_cell = glGetUniformLocation(m_program.id(), "u_cell");
    m_image = glGetUniformLocation(m_program.id(), "u_image");
    m_cover = glGetUniformLocation(m_program.id(), "u_cover");
    m_focus = glGetUniformLocation(m_program.id(), "u_focus");
    m_viewport = glGetUniformLocation(m_program.id(), "u_viewport");
    m_overlay = glGetUniformLocation(m_program.id(), "u_overlay");
    m_opacity = glGetUniformLocation(m_program.id(), "u_opacity");
  }
  glUseProgram(m_program.id());
  glUniform3f(m_shape, wallpaper::mosaic::rowSpacing, wallpaper::mosaic::halfHeight, wallpaper::mosaic::imageInset);
  glUniform2f(m_surface, context.surfaceWidth, context.surfaceHeight);
  glUniformMatrix3fv(m_transform, 1, GL_FALSE, context.transform.m.data());
  const auto& base = colorForRole(ColorRole::Surface);
  const auto& primary = colorForRole(ColorRole::Primary);
  glUniform3f(m_base, base.r, base.g, base.b);
  glUniform3f(m_accent, primary.r, primary.g, primary.b);
  glActiveTexture(GL_TEXTURE0);
  glUniform1i(m_image, 0);
  glUniform2f(m_viewport, offset, offset + viewport);
  glUniform3f(m_focus, focusX, focusY, std::max(1.0F, pitch));
  m_opacityScale = context.opacity;
}

void WallpaperMosaicProgram::draw(
    const wallpaper::mosaic::Frame& frame, float emphasis, const Color& overlay, const TextureHandle& texture
) const {
  glUniform4f(
      m_cell, frame.center.x, frame.center.y, std::lerp(1.0F, wallpaper::mosaic::liftScale, emphasis), frame.pitch
  );
  glUniform1f(m_opacity, m_opacityScale * frame.opacity);
  glUniform4f(m_overlay, overlay.r, overlay.g, overlay.b, overlay.a);
  glBindTexture(GL_TEXTURE_2D, texture.id.value());
  const float aspect = static_cast<float>(std::max(texture.width, 1)) / static_cast<float>(std::max(texture.height, 1));
  constexpr float imageWidth = 1.0F - 2 * wallpaper::mosaic::imageInset;
  constexpr float imageHeight = 2 * wallpaper::mosaic::halfHeight * imageWidth;
  const float scale = texture.valid() ? 1.0F / std::max(imageWidth, aspect * imageHeight) : 0.0F;
  const float cover = scale / std::lerp(1.0F, kPhotoZoom, emphasis);
  glUniform2f(m_cover, cover, cover * aspect);

  constexpr std::array<GLfloat, 8> vertices{-1, -1, 1, -1, -1, 1, 1, 1};
  const auto attr = static_cast<GLuint>(m_position);
  glVertexAttribPointer(attr, 2, GL_FLOAT, GL_FALSE, 0, vertices.data());
  glEnableVertexAttribArray(attr);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glDisableVertexAttribArray(attr);
}
