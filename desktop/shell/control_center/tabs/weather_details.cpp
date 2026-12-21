#include "shell/control_center/tabs/weather_details.h"

#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "shell/visuals/graph.h"
#include "system/weather_service.h"
#include "time/time_format.h"
#include "ui/builders.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <utility>
#include <vector>

namespace control_center {
  namespace {
    std::string uvLevel(double index) {
      const auto level = std::lround(index);
      if (level < 3) {
        return i18n::tr("control-center.weather.uv.low");
      }
      if (level < 6) {
        return i18n::tr("control-center.weather.uv.moderate");
      }
      if (level < 8) {
        return i18n::tr("control-center.weather.uv.high");
      }
      if (level < 11) {
        return i18n::tr("control-center.weather.uv.very-high");
      }
      return i18n::tr("control-center.weather.uv.extreme");
    }
  } // namespace

  std::unique_ptr<Flex> WeatherDetails::create(float scale) {
    m_scale = scale;
    const auto muted = colorSpecFromRole(ColorRole::OnSurfaceVariant);
    const auto caption = Style::fontSizeCaption * scale;
    auto header = ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
        ui::label(
            {.out = &m_title,
             .fontSize = Style::fontSizeTitle * scale,
             .fontWeight = FontWeight::SemiBold,
             .maxLines = 1,
             .flexGrow = 1.0F}
        ),
        ui::label({.out = &m_peak, .fontSize = caption, .color = muted, .maxLines = 1})
    );
    auto times = ui::row({.out = &m_times});
    auto directions = ui::row({.out = &m_directions});
    auto values = ui::row({}, ui::label({.out = &m_value, .fontSize = caption, .color = muted}));
    auto comparisons =
        ui::row({.out = &m_comparisons}, ui::label({.out = &m_comparison, .fontSize = caption, .color = muted}));
    for (auto& hour : m_hours) {
      times->addChild(
          ui::label(
              {.out = &hour.time,
               .fontSize = caption,
               .color = muted,
               .maxLines = 1,
               .textAlign = TextAlign::Center,
               .flexGrow = 1.0F}
          )
      );
      directions->addChild(
          ui::glyph(
              {.out = &hour.arrow,
               .glyph = "arrow-down",
               .glyphSize = Style::controlHeightSm * scale,
               .color = colorSpecFromRole(ColorRole::Primary),
               .flexGrow = 1.0F}
          )
      );
      values->addChild(
          ui::label(
              {.out = &hour.value,
               .fontSize = Style::fontSizeTitle * scale,
               .fontWeight = FontWeight::SemiBold,
               .maxLines = 1,
               .textAlign = TextAlign::Center,
               .flexGrow = 1.0F}
          )
      );
      comparisons->addChild(
          ui::label(
              {.out = &hour.comparison,
               .fontSize = Style::fontSizeBody * scale,
               .color = muted,
               .maxLines = 1,
               .textAlign = TextAlign::Center,
               .flexGrow = 1.0F}
          )
      );
    }
    auto plot = ui::row({.out = &m_plot, .flexGrow = 1.0F});
    auto graph = std::make_unique<Graph>();
    graph->setParticipatesInLayout(false);
    graph->setScroll(0.0F);
    graph->setLineWidth(Style::borderWidth * 1.5F * scale);
    graph->setFillOpacity(0.15F);
    m_graph = graph.get();
    plot->addChild(std::move(graph));
    return ui::column(
        {.out = &root,
         .align = FlexAlign::Stretch,
         .justify = FlexJustify::SpaceBetween,
         .gap = Style::spaceSm * scale,
         .opacity = 0.0F,
         .visible = false,
         .participatesInLayout = false},
        std::move(header), std::move(times), std::move(directions), std::move(plot), std::move(values),
        std::move(comparisons)
    );
  }

  bool WeatherDetails::available(WeatherMetric metric, std::span<const WeatherForecastHour> hours) {
    hours = hours.first(std::min(hours.size(), kMaxHours));
    // Older caches only have the required hourly measurements.
    if (metric == WeatherMetric::FeelsLike) {
      return std::ranges::any_of(hours, [](const auto& hour) { return hour.apparentTemperatureC.has_value(); });
    }
    if (metric == WeatherMetric::UvIndex) {
      return std::ranges::any_of(hours, [](const auto& hour) { return hour.uvIndex.has_value(); });
    }
    return !hours.empty();
  }

  void WeatherDetails::update(
      Renderer& renderer, WeatherMetric metric, const WeatherService& weather,
      std::span<const WeatherForecastHour> hours, const char* timeFormat
  ) {
    m_metric = metric;
    m_count = std::min(hours.size(), m_hours.size());
    const auto visible = hours.first(m_count);
    const auto speed = [&](double kmh) { return std::to_string(std::lround(weather.displayWindSpeed(kmh))); };
    const auto temperature = [&](double celsius) {
      return std::format("{}°", std::lround(weather.displayTemperature(celsius)));
    };
    const bool wind = metric == WeatherMetric::Wind;
    const bool temperaturePair = metric == WeatherMetric::FeelsLike;
    const auto muted = colorSpecFromRole(ColorRole::OnSurfaceVariant);
    m_value->setColor(wind ? muted : colorSpecFromRole(ColorRole::Primary));
    m_comparison->setColor(temperaturePair ? colorSpecFromRole(ColorRole::Secondary) : muted);
    m_directions->setVisible(wind && std::ranges::any_of(visible, [](const auto& h) {
                               return h.windDirectionDeg && h.windSpeedKmh > 0;
                             }));
    m_comparisons->setVisible(
        temperaturePair
        || (wind && std::ranges::any_of(visible, [](const auto& h) { return h.windGustKmh.has_value(); }))
        || (metric == WeatherMetric::Humidity
            && std::ranges::any_of(visible, [](const auto& h) { return h.dewPointC.has_value(); }))
    );
    switch (metric) {
    case WeatherMetric::Wind:
      m_title->setText(i18n::tr("control-center.weather.wind.heading", "unit", weather.displayWindUnit()));
      m_value->setText(i18n::tr("control-center.weather.wind.speed"));
      m_comparison->setText(i18n::tr("control-center.weather.wind.gusts"));
      break;
    case WeatherMetric::FeelsLike:
      m_title->setText(
          i18n::tr("control-center.weather.details.temperature", "unit", weather.displayTemperatureUnit())
      );
      m_value->setText(i18n::tr("control-center.weather.details.feels-like"));
      m_comparison->setText(i18n::tr("control-center.weather.details.actual"));
      break;
    case WeatherMetric::Humidity:
      m_title->setText(i18n::tr("control-center.weather.details.humidity"));
      m_value->setText(i18n::tr("control-center.weather.details.relative"));
      m_comparison->setText(i18n::tr("control-center.weather.details.dew-point"));
      break;
    case WeatherMetric::UvIndex:
      m_title->setText(i18n::tr("control-center.weather.details.uv-index"));
      m_value->setText(i18n::tr("control-center.weather.uv.index"));
      break;
    }

    const auto labelWidth = [&](Label* label) {
      return renderer.measureText(label->text(), label->fontSize(), label->font()).width;
    };
    m_cellWidth = Style::controlHeightSm * m_scale;
    for (std::size_t i = 0; i < m_count; ++i) {
      const auto& hour = hours[i];
      auto& column = m_hours[i];
      column.time->setText(formatIsoTime(hour.timeIso, timeFormat));
      switch (metric) {
      case WeatherMetric::Wind: {
        const bool directed = hour.windDirectionDeg && hour.windSpeedKmh > 0;
        // The forecast gives the bearing the wind comes from. North therefore points down.
        column.arrow->setGlyph(directed ? "arrow-down" : "minus");
        column.arrow->setRotation(
            directed ? static_cast<float>(*hour.windDirectionDeg * std::numbers::pi / 180.0) : 0.0F
        );
        column.value->setText(speed(hour.windSpeedKmh));
        column.comparison->setText(hour.windGustKmh ? speed(*hour.windGustKmh) : "—");
        break;
      }
      case WeatherMetric::FeelsLike:
        column.sample = hour.apparentTemperatureC;
        column.actual = hour.temperatureC;
        column.value->setText(column.sample ? temperature(*column.sample) : "—");
        column.comparison->setText(temperature(column.actual));
        break;
      case WeatherMetric::Humidity:
        column.sample = hour.relativeHumidityPercent;
        column.value->setText(std::format("{}%", hour.relativeHumidityPercent));
        column.comparison->setText(hour.dewPointC ? weather.temperatureLabel(*hour.dewPointC) : "—");
        break;
      case WeatherMetric::UvIndex:
        column.sample = hour.uvIndex;
        column.value->setText(column.sample ? std::format("{:.1f}", *column.sample) : "—");
        break;
      }
      const float widest = std::max(
          {labelWidth(column.time), labelWidth(column.value),
           m_comparisons->visible() ? labelWidth(column.comparison) : 0.0F}
      );
      m_cellWidth = std::max(m_cellWidth, widest + Style::spaceSm * m_scale);
    }
    const float inset = std::max(labelWidth(m_value), m_comparisons->visible() ? labelWidth(m_comparison) : 0.0F)
        + Style::spaceSm * m_scale;
    m_value->setMinWidth(inset);
    m_comparison->setMinWidth(inset);
    const float left = Style::rtl() ? 0.0F : inset;
    m_times->setPadding(0, inset - left, 0, left);
    m_directions->setPadding(0, inset - left, 0, left);
  }

  void WeatherDetails::layout(Renderer& renderer, const Flex& sky) {
    const float space = sky.width() - m_times->paddingLeft() - m_times->paddingRight();
    if (m_count == 0) {
      return;
    }
    const auto count = std::min(m_count, static_cast<std::size_t>(std::max(1.0F, space / m_cellWidth)));
    auto hours = std::span{m_hours}.first(count);
    for (std::size_t i = 0; i < m_hours.size(); ++i) {
      auto& column = m_hours[i];
      column.time->setVisible(i < count);
      column.arrow->setVisible(i < count);
      column.value->setVisible(i < count);
      column.comparison->setVisible(i < count);
    }
    const bool complete = m_metric != WeatherMetric::Wind
        && !hours.empty()
        && std::ranges::all_of(hours, [](const auto& h) { return h.sample.has_value(); });
    m_plot->setVisible(complete && count > 1);
    m_peak->setVisible(complete && m_metric == WeatherMetric::UvIndex);
    if (m_peak->visible()) {
      const auto peak = std::ranges::max_element(hours, {}, &Hour::sample);
      const auto index = *peak->sample;
      m_peak->setText(
          index > 0 ? i18n::tr("control-center.weather.uv.peak", "level", uvLevel(index), "time", peak->time->text())
                    : uvLevel(index)
      );
    }
    root->arrange(renderer, {.x = sky.x(), .y = sky.y(), .width = sky.width(), .height = sky.height()});
    if (m_plot->visible()) {
      plot(renderer, hours);
    }
  }

  void WeatherDetails::plot(Renderer& renderer, std::span<const Hour> hours) {
    const bool compare = m_metric == WeatherMetric::FeelsLike;
    double low = *hours.front().sample;
    double high = low;
    for (const auto& hour : hours) {
      low = std::min(low, *hour.sample);
      high = std::max(high, *hour.sample);
      if (compare) {
        low = std::min(low, hour.actual);
        high = std::max(high, hour.actual);
      }
    }
    if (m_metric == WeatherMetric::UvIndex) {
      low = 0;
      high = std::max(3.0, high);
    } else {
      const double margin = m_metric == WeatherMetric::Humidity ? 5.0 : 1.0;
      low -= margin;
      high += margin;
    }

    const auto center = [](const Label* time) { return time->x() + time->width() * 0.5F; };
    const float first = center(hours.front().time);
    const float last = center(hours.back().time);
    m_graph->setPosition(std::min(first, last), 0);
    m_graph->setSize(std::abs(last - first), m_plot->height());
    const auto series = [&](bool actual) {
      std::vector<float> values;
      for (const auto& hour : hours) {
        const double value = actual ? hour.actual : *hour.sample;
        values.push_back(static_cast<float>((value - low) / (high - low)));
      }
      if (first > last) {
        std::ranges::reverse(values);
      }
      // Graph reserves two leading samples for scrolling. Align the first plotted value with its hour.
      values.insert(values.begin(), 2, values.front());
      return values;
    };
    m_graph->setValues(series(false));
    m_graph->setValues2(compare ? series(true) : std::vector<float>{});
    m_graph->sync(renderer);
  }
} // namespace control_center
