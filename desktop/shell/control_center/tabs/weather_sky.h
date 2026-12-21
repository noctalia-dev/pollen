#pragma once

#include <memory>
#include <string>

class Flex;
class Image;
class Label;
class Renderer;
struct WeatherSnapshot;

namespace control_center {

  class WeatherSky {
  public:
    std::unique_ptr<Flex> create(float scale);
    void update(Renderer& renderer, const WeatherSnapshot* weather, const char* timeFormat);

  private:
    struct Illustration {
      Image* image = nullptr;
      std::string source;
      void draw(Renderer& renderer, std::string svg, float width);
    };

    Flex* m_daylight = nullptr;
    Illustration m_arc;
    Label* m_sunrise = nullptr;
    Label* m_sunset = nullptr;
    Label* m_duration = nullptr;
    Illustration m_moon;
    Label* m_phase = nullptr;
    Label* m_light = nullptr;
    Label* m_nextPhase = nullptr;
    Label* m_nextDate = nullptr;
    float m_scale = 1.0F;
  };

} // namespace control_center
