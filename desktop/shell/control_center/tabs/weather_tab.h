#pragma once

#include "core/timer_manager.h"
#include "render/animation/animation_manager.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/weather_details.h"
#include "shell/control_center/tabs/weather_sky.h"
#include "shell/render/shell_render_styles.h"
#include "shell/render/weather_effect_rain_simulation.h"
#include "shell/render/weather_effect_snow_simulation.h"

#include <array>
#include <cstdint>
#include <optional>

namespace ui {
  class ActionItem;
}

class Box;
class WeatherEffectNode;
class Flex;
class Glyph;
class InputArea;
class Label;
class ScrollView;
class Separator;
class Segmented;
class WeatherService;
class ConfigService;
struct WeatherSnapshot;

class WeatherTab : public Tab {
public:
  WeatherTab(WeatherService* weather, ConfigService* config);

  std::unique_ptr<Flex> create() override;
  bool hasConditions() const;
  const ScrollView* sizingScroll() const noexcept override { return hasConditions() ? m_view.scroll : nullptr; }
  void setActive(bool active) override;
  void onClose() override;
  void onFrameTick(float deltaMs, Renderer& renderer) override;

private:
  enum class ForecastView : std::uint8_t {
    Daily = 0,
    Hourly = 1,
  };

  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  std::unique_ptr<Flex> createCurrent();
  std::unique_ptr<Flex> createForecast();
  void selectMetric(std::optional<control_center::WeatherMetric> metric);
  void syncForecast(Renderer& renderer, const WeatherSnapshot& snapshot, const char* timeFormat);
  void beginForecastSlideOut(ForecastView nextView);
  void beginForecastSlideIn();
  void applyForecastSlide(float progress, bool slidingIn);
  void cancelForecastSlide();
  void hideEffect();
  static WeatherEffectType effectForWeatherCode(std::int32_t code, bool isDay);

  static constexpr std::size_t kForecastRowCount = 7;

  WeatherService* m_weather = nullptr;
  ConfigService* m_config = nullptr;
  Timer m_clockTimer;
  struct ForecastRow {
    Flex* row = nullptr;
    Separator* separator = nullptr;
    Glyph* glyph = nullptr;
    Label* time = nullptr;
    Label* condition = nullptr;
    Glyph* leadIcon = nullptr;
    Label* leadValue = nullptr;
    Glyph* endIcon = nullptr;
    Label* endValue = nullptr;
    InputArea* hit = nullptr;
  };

  struct MetricButton {
    ui::ActionItem* button = nullptr;
    Glyph* chevron = nullptr;
    Label* value = nullptr;
  };

  struct View {
    Flex* root = nullptr;
    ScrollView* scroll = nullptr;
    Flex* current = nullptr;
    Flex* prompt = nullptr;
    Label* promptTitle = nullptr;
    Label* promptBody = nullptr;
    Button* settings = nullptr;
    Flex* details = nullptr;
    Separator* divider = nullptr;
    Flex* forecast = nullptr;
    Flex* rows = nullptr;
    Segmented* picker = nullptr;
    Label* emptyForecast = nullptr;
    std::array<ForecastRow, kForecastRowCount> forecastRows{};
    Glyph* glyph = nullptr;
    Label* temperature = nullptr;
    Flex* summary = nullptr;
    Flex* highLow = nullptr;
    Label* high = nullptr;
    Label* low = nullptr;
    Label* condition = nullptr;
    Flex* place = nullptr;
    Label* location = nullptr;
    Label* status = nullptr;
    std::array<MetricButton, 4> metrics{};
    MetricButton& metric(control_center::WeatherMetric id) { return metrics[static_cast<std::size_t>(id)]; }
    std::optional<control_center::WeatherMetric> selected;
    Flex* skyView = nullptr;
    control_center::WeatherDetails hourly;
    control_center::WeatherSky sky;
    WeatherEffectNode* effect = nullptr;
    Box* scrim = nullptr;
  } m_view;

  WeatherEffectType m_activeEffect = WeatherEffectType::None;
  ForecastView m_forecastView = ForecastView::Daily;
  int m_forecastSlideDirection = 0;
  ForecastView m_pendingForecastView = ForecastView::Daily;
  bool m_startForecastSlideIn = false;
  AnimationManager::Id m_forecastSlideAnimId = 0;
  float m_forecastRowsBaseX = 0.0F;
  float m_forecastRowsBaseY = 0.0F;
  float m_shaderTime = 0.0F;
  WeatherEffectRainSimulation m_rainDrops;
  WeatherEffectSnowSimulation m_snowFlakes;
};
