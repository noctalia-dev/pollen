#include "render/programs/rect_program.h"

#include "render/core/render_math.h"
#include "render/core/render_styles.h"
#include "render/programs/sdf_coverage_glsl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

  constexpr char kVertexShaderSource[] = R"(
precision highp float;

attribute vec2 a_position;
uniform vec2 u_surface_size;
uniform vec2 u_quad_size;
uniform vec2 u_rect_origin;
uniform vec2 u_rect_size;
uniform mat3 u_transform;
varying vec2 v_pixel;

vec2 to_ndc(vec2 pixel_pos) {
    vec2 normalized = pixel_pos / u_surface_size;
    return vec2(normalized.x * 2.0 - 1.0, 1.0 - normalized.y * 2.0);
}

void main() {
    vec2 local = a_position * u_quad_size;
    vec3 pixel = u_transform * vec3(local, 1.0);
    v_pixel = local - u_rect_origin;
    gl_Position = vec4(to_ndc(pixel.xy), 0.0, 1.0);
}
)";

  constexpr std::string_view kFragmentShaderPrefix = R"(
precision highp float;

uniform vec2 u_rect_size;
uniform vec2 u_pixel_scale;
uniform vec4 u_color;
uniform vec4 u_border_color;
uniform int u_fill_mode;
uniform vec2 u_gradient_direction;
uniform vec4 u_gradient_stops;
uniform vec4 u_gradient_color0;
uniform vec4 u_gradient_color1;
uniform vec4 u_gradient_color2;
uniform vec4 u_gradient_color3;
uniform vec4 u_radii;  // tl, tr, br, bl
uniform float u_border_width;
uniform int u_axis_aligned;
varying vec2 v_pixel;

// Exact Euclidean rounded-rect SDF + unit outward screen-space normal (distance, nx, ny).
vec3 shape_sdf(vec2 point, vec2 size, vec4 radii) {
    vec2 half_size = 0.5 * size;
    vec4 r = clamp(radii, vec4(0.0), vec4(min(half_size.x, half_size.y)));
    vec2 p = point - half_size;
    bool left_half = p.x < 0.0;
    bool top_half = p.y < 0.0;
    vec2 side = vec2(left_half ? -1.0 : 1.0, top_half ? -1.0 : 1.0);
    float radius = left_half ? (top_half ? r.x : r.w) : (top_half ? r.y : r.z);

    vec2 q = abs(p) - half_size + vec2(radius);
    if (q.x > 0.0 && q.y > 0.0) {
        float l = length(q);
        return vec3(l - radius, side * (q / l));
    }
    return q.x > q.y ? vec3(q.x - radius, side.x, 0.0) : vec3(q.y - radius, 0.0, side.y);
}
)";

  constexpr std::string_view kFragmentShaderSuffix = R"(
float coverage_for(vec3 sdf) {
    if (u_axis_aligned == 1) {
        return square_coverage(sdf.x, sdf.yz);
    }
    return clamp(0.5 - sdf.x, 0.0, 1.0);
}

float gradient_segment_t(float position, float start, float end) {
    return clamp((position - start) / max(end - start, 0.0001), 0.0, 1.0);
}

vec4 gradient_fill(float position) {
    vec4 stops = clamp(u_gradient_stops, vec4(0.0), vec4(1.0));
    stops.y = max(stops.y, stops.x);
    stops.z = max(stops.z, stops.y);
    stops.w = max(stops.w, stops.z);

    vec4 c0 = u_gradient_color0;
    vec4 c1 = u_gradient_color1;
    vec4 c2 = u_gradient_color2;
    vec4 c3 = u_gradient_color3;

    if (position <= stops.y) {
        return mix(c0, c1, gradient_segment_t(position, stops.x, stops.y));
    }
    if (position <= stops.z) {
        return mix(c1, c2, gradient_segment_t(position, stops.y, stops.z));
    }
    return mix(c2, c3, gradient_segment_t(position, stops.z, stops.w));
}

void main() {
    float dev_scale = min(u_pixel_scale.x, u_pixel_scale.y);
    vec2 local_point = v_pixel * u_pixel_scale;
    vec2 rect_size = u_rect_size * u_pixel_scale;
    vec4 rect_radii = u_radii * dev_scale;
    float border_width = u_border_width * dev_scale;
    vec2 uv = clamp(v_pixel / max(u_rect_size, vec2(1e-5)), vec2(0.0), vec2(1.0));

    vec3 outer_sdf = shape_sdf(local_point, rect_size, rect_radii);
    float outer_coverage = coverage_for(outer_sdf);

    float gradient_pos = clamp(dot(uv, u_gradient_direction), 0.0, 1.0);
    vec4 fill_base;
    if (u_fill_mode == 0) {
        fill_base = vec4(0.0);
    } else if (u_fill_mode == 1) {
        fill_base = u_color;
    } else {
        fill_base = gradient_fill(gradient_pos);
    }

    if (border_width <= 0.0 || u_border_color.a <= 0.0) {
        float out_alpha = fill_base.a * outer_coverage;
        if (out_alpha <= 0.0) {
            discard;
        }
        gl_FragColor = vec4(fill_base.rgb * out_alpha, out_alpha);
        return;
    }

    // Snap axis-aligned border segments to whole device pixels while keeping curved
    // segments at least their unrounded device width so 45-degree arcs do not thin.
    if (u_axis_aligned == 1) {
        float snapped_w = max(1.0, floor(border_width + 0.5));
        float curve_t = smoothstep(0.0, 0.18, min(abs(outer_sdf.y), abs(outer_sdf.z)));
        border_width = mix(snapped_w, max(snapped_w, border_width), curve_t);
    }
    vec2 inner_size = rect_size - vec2(border_width * 2.0);
    float inner_coverage = 0.0;
    if (inner_size.x > 0.0 && inner_size.y > 0.0) {
        vec4 inner_radii = max(rect_radii - vec4(border_width), vec4(0.0));
        inner_coverage = coverage_for(shape_sdf(local_point - vec2(border_width), inner_size, inner_radii));
    }
    float fill_cov = min(inner_coverage, outer_coverage);
    float ring_cov = max(outer_coverage - fill_cov, 0.0);

    if (fill_base.a <= 0.0) {
        float out_alpha = u_border_color.a * ring_cov;
        if (out_alpha <= 0.0) {
            discard;
        }
        gl_FragColor = vec4(u_border_color.rgb * out_alpha, out_alpha);
        return;
    }

    // Blend fill and border in linear light where they share an inner transition pixel.
    float w_b = u_border_color.a * ring_cov;
    float w_f = fill_base.a * fill_cov;
    float out_alpha = w_b + w_f;
    if (out_alpha <= 0.0) {
        discard;
    }
    vec3 out_srgb;
    if (w_b <= 0.0) {
        out_srgb = fill_base.rgb;
    } else if (w_f <= 0.0) {
        out_srgb = u_border_color.rgb;
    } else {
        float t = w_f / out_alpha;
        out_srgb = linear_to_srgb(mix(srgb_to_linear(u_border_color.rgb), srgb_to_linear(fill_base.rgb), t));
    }
    gl_FragColor = vec4(out_srgb * out_alpha, out_alpha);
}
)";

} // namespace

void RectProgram::ensureInitialized() {
  if (m_program.isValid()) {
    return;
  }

  std::string fragmentSource;
  fragmentSource.reserve(
      kFragmentShaderPrefix.size()
      + render::glsl::kSquareCoverageSource.size()
      + render::glsl::kSrgbTransferSource.size()
      + kFragmentShaderSuffix.size()
  );
  fragmentSource.append(kFragmentShaderPrefix);
  fragmentSource.append(render::glsl::kSquareCoverageSource);
  fragmentSource.append(render::glsl::kSrgbTransferSource);
  fragmentSource.append(kFragmentShaderSuffix);
  m_program.create(kVertexShaderSource, fragmentSource.c_str());
  m_positionLocation = glGetAttribLocation(m_program.id(), "a_position");
  m_surfaceSizeLocation = glGetUniformLocation(m_program.id(), "u_surface_size");
  m_quadSizeLocation = glGetUniformLocation(m_program.id(), "u_quad_size");
  m_rectOriginLocation = glGetUniformLocation(m_program.id(), "u_rect_origin");
  m_rectSizeLocation = glGetUniformLocation(m_program.id(), "u_rect_size");
  m_pixelScaleLocation = glGetUniformLocation(m_program.id(), "u_pixel_scale");
  m_colorLocation = glGetUniformLocation(m_program.id(), "u_color");
  m_borderColorLocation = glGetUniformLocation(m_program.id(), "u_border_color");
  m_fillModeLocation = glGetUniformLocation(m_program.id(), "u_fill_mode");
  m_gradientDirectionLocation = glGetUniformLocation(m_program.id(), "u_gradient_direction");
  m_gradientStopsLocation = glGetUniformLocation(m_program.id(), "u_gradient_stops");
  m_gradientColor0Location = glGetUniformLocation(m_program.id(), "u_gradient_color0");
  m_gradientColor1Location = glGetUniformLocation(m_program.id(), "u_gradient_color1");
  m_gradientColor2Location = glGetUniformLocation(m_program.id(), "u_gradient_color2");
  m_gradientColor3Location = glGetUniformLocation(m_program.id(), "u_gradient_color3");
  m_radiiLocation = glGetUniformLocation(m_program.id(), "u_radii");
  m_borderWidthLocation = glGetUniformLocation(m_program.id(), "u_border_width");
  m_axisAlignedLocation = glGetUniformLocation(m_program.id(), "u_axis_aligned");
  m_transformLocation = glGetUniformLocation(m_program.id(), "u_transform");

  if (m_positionLocation < 0
      || m_surfaceSizeLocation < 0
      || m_quadSizeLocation < 0
      || m_rectOriginLocation < 0
      || m_rectSizeLocation < 0
      || m_pixelScaleLocation < 0
      || m_colorLocation < 0
      || m_borderColorLocation < 0
      || m_fillModeLocation < 0
      || m_gradientDirectionLocation < 0
      || m_radiiLocation < 0
      || m_gradientStopsLocation < 0
      || m_gradientColor0Location < 0
      || m_gradientColor1Location < 0
      || m_gradientColor2Location < 0
      || m_gradientColor3Location < 0
      || m_borderWidthLocation < 0
      || m_axisAlignedLocation < 0
      || m_transformLocation < 0) {
    throw std::runtime_error("failed to query rounded-rect shader locations");
  }
}

void RectProgram::destroy() {
  m_program.destroy();
  m_positionLocation = -1;
  m_surfaceSizeLocation = -1;
  m_quadSizeLocation = -1;
  m_rectOriginLocation = -1;
  m_rectSizeLocation = -1;
  m_pixelScaleLocation = -1;
  m_colorLocation = -1;
  m_borderColorLocation = -1;
  m_fillModeLocation = -1;
  m_gradientDirectionLocation = -1;
  m_gradientStopsLocation = -1;
  m_gradientColor0Location = -1;
  m_gradientColor1Location = -1;
  m_gradientColor2Location = -1;
  m_gradientColor3Location = -1;
  m_radiiLocation = -1;
  m_borderWidthLocation = -1;
  m_axisAlignedLocation = -1;
  m_transformLocation = -1;
}

void RectProgram::abandon() noexcept { m_program.abandon(); }

void RectProgram::draw(
    float surfaceWidth, float surfaceHeight, std::uint32_t viewportWidth, std::uint32_t viewportHeight, float width,
    float height, const RoundedRectStyle& style, const Mat3& transform
) const {
  if (!m_program.isValid() || width <= 0.0F || height <= 0.0F) {
    return;
  }

  const std::array<GLfloat, 12> vertices = {
      0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F, 1.0F, 0.0F, 1.0F, 1.0F,
  };

  const float sx = surfaceWidth > 0.0F && viewportWidth > 0U ? static_cast<float>(viewportWidth) / surfaceWidth : 1.0F;
  const float sy =
      surfaceHeight > 0.0F && viewportHeight > 0U ? static_cast<float>(viewportHeight) / surfaceHeight : 1.0F;
  const float px = std::max(1e-4F, std::hypot(sx * transform.m[0], sy * transform.m[1]));
  const float py = std::max(1e-4F, std::hypot(sx * transform.m[3], sy * transform.m[4]));
  const float minDevScale = std::min(px, py);
  const float aaSlack = minDevScale < 1.0F ? std::min(2.0F / minDevScale, 32.0F) : 2.0F;

  Mat3 drawTransform = transform;
  float drawWidth = width;
  float drawHeight = height;
  const float drawBorderWidth = std::max(0.0F, style.borderWidth);

  const bool snapUnitAligned = isUnitAxisAligned(transform);
  if (snapUnitAligned) {
    const float origTx = transform.m[6];
    const float origTy = transform.m[7];
    const float signX = transform.m[0] < 0.0F ? -1.0F : 1.0F;
    const float signY = transform.m[4] < 0.0F ? -1.0F : 1.0F;
    drawTransform.m[6] = roundBufferPixel(origTx * sx) / sx;
    drawTransform.m[7] = roundBufferPixel(origTy * sy) / sy;
    drawWidth = snapSpanToBufferPixels(origTx, width, signX, sx);
    drawHeight = snapSpanToBufferPixels(origTy, height, signY, sy);
  }

  const float maxBorderWidth = snapUnitAligned && drawBorderWidth > 0.0F
      ? std::max(drawBorderWidth, std::max(1.0F, std::round(drawBorderWidth * minDevScale)) / minDevScale)
      : drawBorderWidth;
  const float padding = maxBorderWidth + aaSlack;
  const float quadWidth = drawWidth + padding * 2.0F;
  const float quadHeight = drawHeight + padding * 2.0F;
  const float rectOrigin = padding;
  const Mat3 quadTransform = drawTransform * Mat3::translation(-padding, -padding);

  glUseProgram(m_program.id());
  glUniform2f(m_surfaceSizeLocation, surfaceWidth, surfaceHeight);
  glUniform2f(m_quadSizeLocation, quadWidth, quadHeight);
  glUniform2f(m_rectOriginLocation, rectOrigin, rectOrigin);
  glUniform2f(m_rectSizeLocation, drawWidth, drawHeight);
  glUniform2f(m_pixelScaleLocation, px, py);
  glUniform4f(m_colorLocation, style.fill.r, style.fill.g, style.fill.b, style.fill.a);
  glUniform4f(m_borderColorLocation, style.border.r, style.border.g, style.border.b, style.border.a);
  int fillMode = 0;
  if (style.fillMode == FillMode::Solid) {
    fillMode = 1;
  } else if (style.fillMode == FillMode::LinearGradient) {
    fillMode = 2;
  }
  glUniform1i(m_fillModeLocation, fillMode);
  glUniform2f(
      m_gradientDirectionLocation, style.gradientDirection == GradientDirection::Horizontal ? 1.0F : 0.0F,
      style.gradientDirection == GradientDirection::Vertical ? 1.0F : 0.0F
  );
  const auto& stop0 = style.gradientStops[0];
  const auto& stop1 = style.gradientStops[1];
  const auto& stop2 = style.gradientStops[2];
  const auto& stop3 = style.gradientStops[3];
  glUniform4f(m_gradientStopsLocation, stop0.position, stop1.position, stop2.position, stop3.position);
  glUniform4f(m_gradientColor0Location, stop0.color.r, stop0.color.g, stop0.color.b, stop0.color.a);
  glUniform4f(m_gradientColor1Location, stop1.color.r, stop1.color.g, stop1.color.b, stop1.color.a);
  glUniform4f(m_gradientColor2Location, stop2.color.r, stop2.color.g, stop2.color.b, stop2.color.a);
  glUniform4f(m_gradientColor3Location, stop3.color.r, stop3.color.g, stop3.color.b, stop3.color.a);
  glUniform4f(m_radiiLocation, style.radius.tl, style.radius.tr, style.radius.br, style.radius.bl);
  glUniform1f(m_borderWidthLocation, drawBorderWidth);
  glUniform1i(m_axisAlignedLocation, snapUnitAligned ? 1 : 0);
  glUniformMatrix3fv(m_transformLocation, 1, GL_FALSE, quadTransform.m.data());
  const auto posAttr = static_cast<GLuint>(m_positionLocation);
  glVertexAttribPointer(posAttr, 2, GL_FLOAT, GL_FALSE, 0, vertices.data());
  glEnableVertexAttribArray(posAttr);
  glDrawArrays(GL_TRIANGLES, 0, 6);
  glDisableVertexAttribArray(posAttr);
}
