#include "shell/render/programs/weather_effect_program.h"

#include "render/core/texture_handle.h"
#include "shell/render/programs/weather_effect_cloud_glsl.h"
#include "shell/render/programs/weather_effect_common_glsl.h"
#include "shell/render/programs/weather_effect_rain_glsl.h"
#include "shell/render/programs/weather_effect_snow_glsl.h"
#include "shell/render/programs/weather_effect_stars_glsl.h"
#include "shell/render/programs/weather_effect_sun_glsl.h"

#include <array>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

  struct EffectShader {
    std::size_t index; // slot in m_programs
    const char* fragment;
  };

  std::optional<EffectShader> effectShader(WeatherEffectType type) {
    switch (type) {
    case WeatherEffectType::Sun:
      return EffectShader{0, weather_effect_shader::kSunFragment};
    case WeatherEffectType::Snow:
      return EffectShader{1, weather_effect_shader::kSnowFragment};
    case WeatherEffectType::Rain:
      return EffectShader{2, weather_effect_shader::kRainFragment};
    case WeatherEffectType::Cloud:
    case WeatherEffectType::Fog: // Cloud with alternative=1
      return EffectShader{3, weather_effect_shader::kCloudFragment};
    case WeatherEffectType::Stars:
      return EffectShader{4, weather_effect_shader::kStarsFragment};
    case WeatherEffectType::None:
      return std::nullopt;
    }
    return std::nullopt;
  }

} // namespace

void WeatherEffectProgram::destroy() {
  for (auto& pd : m_programs) {
    pd.program.destroy();
  }
}

void WeatherEffectProgram::abandon() noexcept {
  for (auto& pd : m_programs) {
    pd.program.abandon();
  }
}

void WeatherEffectProgram::initProgram(std::size_t index, const char* fragSource) {
  std::string fullFrag = std::string(weather_effect_shader::kCommonFragment) + fragSource;

  auto& pd = m_programs[index];
  pd.program.create(weather_effect_shader::kVertexShader, fullFrag.c_str());

  auto id = pd.program.id();
  pd.positionLoc = glGetAttribLocation(id, "a_position");
  pd.surfaceSizeLoc = glGetUniformLocation(id, "u_surface_size");
  pd.quadSizeLoc = glGetUniformLocation(id, "u_quad_size");
  pd.transformLoc = glGetUniformLocation(id, "u_transform");
  pd.timeLoc = glGetUniformLocation(id, "u_time");
  pd.itemWidthLoc = glGetUniformLocation(id, "u_item_width");
  pd.itemHeightLoc = glGetUniformLocation(id, "u_item_height");
  pd.bgColorLoc = glGetUniformLocation(id, "u_bg_color");
  pd.accentColorLoc = glGetUniformLocation(id, "u_accent_color");
  pd.radiusLoc = glGetUniformLocation(id, "u_radius");
  pd.alternativeLoc = glGetUniformLocation(id, "u_alternative");
  pd.particlesLoc = glGetUniformLocation(id, "u_particles");
  pd.particleCountLoc = glGetUniformLocation(id, "u_particle_count");

  if (pd.positionLoc < 0 || pd.surfaceSizeLoc < 0 || pd.transformLoc < 0) {
    throw std::runtime_error("failed to query effect shader locations");
  }
}

void WeatherEffectProgram::draw(
    TextureId particles, float surfaceWidth, float surfaceHeight, float width, float height,
    const WeatherEffectStyle& style, const Mat3& transform
) {
  const auto shader = effectShader(style.type);
  if (!shader.has_value() || width <= 0.0F || height <= 0.0F) {
    return;
  }

  if (!m_programs[shader->index].program.isValid()) {
    initProgram(shader->index, shader->fragment);
  }
  const auto& pd = m_programs[shader->index];

  static constexpr float kQuad[] = {
      0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F, 1.0F, 0.0F, 1.0F, 1.0F,
  };

  glUseProgram(pd.program.id());

  glUniform2f(pd.surfaceSizeLoc, surfaceWidth, surfaceHeight);
  glUniform2f(pd.quadSizeLoc, width, height);
  glUniformMatrix3fv(pd.transformLoc, 1, GL_FALSE, transform.m.data());

  if (pd.timeLoc >= 0) {
    glUniform1f(pd.timeLoc, style.time);
  }
  if (pd.itemWidthLoc >= 0) {
    glUniform1f(pd.itemWidthLoc, width);
  }
  if (pd.itemHeightLoc >= 0) {
    glUniform1f(pd.itemHeightLoc, height);
  }
  if (pd.bgColorLoc >= 0) {
    glUniform4f(pd.bgColorLoc, style.bgColor.r, style.bgColor.g, style.bgColor.b, style.bgColor.a);
  }
  if (pd.accentColorLoc >= 0) {
    glUniform4f(pd.accentColorLoc, style.accentColor.r, style.accentColor.g, style.accentColor.b, style.accentColor.a);
  }
  if (pd.radiusLoc >= 0) {
    glUniform1f(pd.radiusLoc, style.radius);
  }
  if (pd.alternativeLoc >= 0) {
    glUniform1f(pd.alternativeLoc, style.type == WeatherEffectType::Fog ? 1.0F : 0.0F);
  }
  if (pd.particlesLoc >= 0) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(particles.value()));
    glUniform1i(pd.particlesLoc, 0);
  }
  if (pd.particleCountLoc >= 0) {
    glUniform1i(pd.particleCountLoc, particles.valid() ? style.particleCount : 0);
  }

  auto posAttr = static_cast<GLuint>(pd.positionLoc);
  glVertexAttribPointer(posAttr, 2, GL_FLOAT, GL_FALSE, 0, kQuad);
  glEnableVertexAttribArray(posAttr);
  glDrawArrays(GL_TRIANGLES, 0, 6);
  glDisableVertexAttribArray(posAttr);
}
