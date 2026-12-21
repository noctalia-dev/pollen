#pragma once

#include <array>
#include <memory>
#include <optional>
#include <span>

class Flex;
class Glyph;
class Graph;
class Label;
class Renderer;
class WeatherService;
struct WeatherForecastHour;

namespace control_center {
  enum class WeatherMetric { FeelsLike, Wind, Humidity, UvIndex };

  class WeatherDetails {
  public:
    std::unique_ptr<Flex> create(float scale);
    static bool available(WeatherMetric metric, std::span<const WeatherForecastHour> hours);
    void update(
        Renderer& renderer, WeatherMetric metric, const WeatherService& weather,
        std::span<const WeatherForecastHour> hours, const char* timeFormat
    );
    void layout(Renderer& renderer, const Flex& sky);

    Flex* root = nullptr;

  private:
    struct Hour {
      Label* time = nullptr;
      Glyph* arrow = nullptr;
      Label* value = nullptr;
      Label* comparison = nullptr;
      std::optional<double> sample;
      double actual = 0;
    };
    void plot(Renderer& renderer, std::span<const Hour> hours);

    static constexpr std::size_t kMaxHours = 6;
    std::array<Hour, kMaxHours> m_hours{};
    WeatherMetric m_metric = WeatherMetric::Wind;
    Label* m_title = nullptr;
    Label* m_peak = nullptr;
    Label* m_value = nullptr;
    Label* m_comparison = nullptr;
    Flex* m_times = nullptr;
    Flex* m_directions = nullptr;
    Flex* m_comparisons = nullptr;
    Flex* m_plot = nullptr;
    Graph* m_graph = nullptr;
    std::size_t m_count = 0;
    float m_cellWidth = 0;
    float m_scale = 1;
  };
} // namespace control_center
