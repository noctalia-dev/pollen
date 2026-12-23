#include "shell/control_center/tabs/weather_sky.h"

#include "i18n/i18n.h"
#include "render/codecs/svg_rasterizer.h"
#include "render/core/texture_manager.h"
#include "shell/control_center/tab.h"
#include "system/moon_phase.h"
#include "system/weather_service.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/controls/image.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <ctime>
#include <format>
#include <optional>

namespace control_center {
  namespace {
    constexpr float kMoonSize = Style::controlHeightLg;
    constexpr float kArcHeight = Style::controlHeightLg + Style::spaceSm;

    std::string phaseName(std::size_t index) {
      static constexpr std::array keys{
          "control-center.weather.moon.new",           "control-center.weather.moon.waxing-crescent",
          "control-center.weather.moon.first-quarter", "control-center.weather.moon.waxing-gibbous",
          "control-center.weather.moon.full",          "control-center.weather.moon.waning-gibbous",
          "control-center.weather.moon.last-quarter",  "control-center.weather.moon.waning-crescent"
      };
      return i18n::tr(keys[index]);
    }

    // The projected terminator is half an ellipse. Mirror the disc for the southern hemisphere.
    std::string moonDisc(const moon::Phase& phase, bool south) {
      return std::format(
          R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">
        <defs>
          <radialGradient id="light" cx=".62" cy=".35" r=".7">
            <stop stop-color="{0}"/><stop offset="1" stop-color="{1}"/>
          </radialGradient>
        </defs>
        <circle cx="50" cy="50" r="48" fill="{2}" stroke="{1}" stroke-opacity=".4"/>
        <path transform="{3}" d="M50 2 A48 48 0 0 1 50 98 A{4:.2f} 48 0 0 {5} 50 2Z" fill="url(#light)"/>
        <g fill="{2}" opacity=".16">
          <path d="M18 29 Q20 17 35 21 Q48 13 54 27 Q70 25 64 40 T47 52 Q38 65 32 49 Q15 50 18 29Z"/>
          <circle cx="76" cy="46" r="9"/><circle cx="64" cy="61" r="6"/>
          <circle cx="39" cy="76" r="10"/><circle cx="25" cy="62" r="4"/>
          <circle cx="70" cy="76" r="3"/><circle cx="69" cy="23" r="5"/>
        </g>
      </svg>)svg",
          formatRgbHex(colorForRole(ColorRole::OnSurface)), formatRgbHex(colorForRole(ColorRole::Secondary)),
          formatRgbHex(colorForRole(ColorRole::SurfaceContainerHighest)),
          phase.waxing != south ? "" : "translate(100 0) scale(-1 1)", 48 * std::abs(2 * phase.illuminated - 1),
          phase.illuminated >= 0.5 ? 1 : 0
      );
    }

    std::string daylightArc(double progress) {
      const auto accent = formatRgbHex(colorForRole(ColorRole::Primary));
      const auto muted = formatRgbHex(colorForRole(ColorRole::OnSurfaceVariant));
      const double t = std::clamp(progress, 0.0, 1.0);
      // Evaluate the same quadratic as the SVG arc for the sun marker.
      const double x = 10 + t * 380;
      const double y = 52 - 160 * t * (1 - t);
      return std::format(
          R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 400 60">
        <defs>
          <linearGradient id="sky" x2="0" y2="1">
            <stop stop-color="{0}" stop-opacity=".28"/><stop offset="1" stop-color="{0}" stop-opacity=".02"/>
          </linearGradient>
          <clipPath id="elapsed"><rect width="{2:.1f}" height="60"/></clipPath>
        </defs>
        <path d="M0 52H400" stroke="{1}" stroke-opacity=".35"/>
        <path d="M10 52 Q200 -28 390 52" stroke="{1}" stroke-dasharray="3 4" stroke-opacity=".7" fill="none"/>
        <path d="M10 52 Q200 -28 390 52" fill="url(#sky)" stroke="{0}" stroke-width="2" clip-path="url(#elapsed)"/>
        <g fill="{0}"><circle cx="10" cy="52" r="3"/><circle cx="390" cy="52" r="3"/>
        <g transform="translate({2:.1f} {3:.1f})" opacity="{4}">
          <circle r="12" opacity=".17"/><circle r="7" stroke="{5}" stroke-width="2"/>
        </g></g>
      </svg>)svg",
          accent, muted, x, y, progress >= 0 && progress <= 1 ? 1 : 0, formatRgbHex(colorForRole(ColorRole::Surface))
      );
    }

    std::optional<int> minutesOfDay(const std::string& iso) {
      std::tm time{};
      if (!strptime(iso.c_str(), "%Y-%m-%dT%H:%M", &time)) {
        return std::nullopt;
      }
      return time.tm_hour * 60 + time.tm_min;
    }
  } // namespace

  void WeatherSky::Illustration::draw(Renderer& renderer, std::string svg, float width) {
    if (source == svg) {
      return;
    }
    const std::span bytes{reinterpret_cast<const std::uint8_t*>(svg.data()), svg.size()};
    const auto art = codecs::rasterizeSvg(bytes, static_cast<int>(std::ceil(width * 2)), {});
    if (art
        && image->setSourceRaw(
            renderer, art->rgba.data(), art->rgba.size(), art->width, art->height, art->width * 4, PixmapFormat::RGBA
        )) {
      source = std::move(svg);
    }
  }

  std::unique_ptr<Flex> WeatherSky::create(float scale) {
    m_scale = scale;
    const auto muted = colorSpecFromRole(ColorRole::OnSurfaceVariant);
    const auto accent = colorSpecFromRole(ColorRole::Primary);
    auto boundary = [&](std::string icon, Label** out) {
      return ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceXs * scale},
          ui::glyph({.glyph = std::move(icon), .glyphSize = kRowGlyphSize * scale, .color = accent}),
          ui::label({.out = out, .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold}})
      );
    };
    return ui::column(
        {.align = FlexAlign::Stretch, .gap = Style::spaceMd * scale},
        ui::column(
            {.out = &m_daylight, .align = FlexAlign::Stretch, .gap = Style::spaceSm * scale},
            ui::image({.out = &m_arc.image, .fit = ImageFit::Stretch, .height = kArcHeight * scale}),
            ui::row(
                {.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween, .gap = Style::spaceSm * scale},
                boundary("weather-sunrise", &m_sunrise),
                ui::label(
                    {.out = &m_duration,
                     .font = {.size = Style::fontSizeCaption * scale},
                     .color = muted,
                     .maxLines = 1,
                     .textAlign = TextAlign::Center,
                     .flexGrow = 1.0F}
                ),
                boundary("weather-sunset", &m_sunset)
            ),
            ui::separator({.thickness = Style::borderWidth * scale, .spacing = Style::spaceSm * scale})
        ),
        ui::row(
            {.align = FlexAlign::Center, .gap = Style::spaceMd * scale},
            ui::image({.out = &m_moon.image, .width = kMoonSize * scale, .height = kMoonSize * scale}),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceXs * scale, .flexGrow = 1.0F},
                ui::label(
                    {.out = &m_phase,
                     .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold},
                     .maxLines = 1}
                ),
                ui::label(
                    {.out = &m_light, .font = {.size = Style::fontSizeCaption * scale}, .color = muted, .maxLines = 1}
                )
            ),
            ui::column(
                {.align = FlexAlign::End, .gap = Style::spaceXs * scale},
                ui::label(
                    {.out = &m_nextPhase,
                     .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold},
                     .color = accent,
                     .maxLines = 1}
                ),
                ui::label(
                    {.out = &m_nextDate,
                     .font = {.size = Style::fontSizeCaption * scale},
                     .color = muted,
                     .maxLines = 1}
                )
            )
        )
    );
  }

  void WeatherSky::update(Renderer& renderer, const WeatherSnapshot* weather, const char* timeFormat) {
    using namespace std::chrono;
    const auto now = floor<minutes>(system_clock::now());
    const auto phase = moon::phaseAt(now);
    m_moon.draw(renderer, moonDisc(phase, weather && weather->latitude < 0), kMoonSize * m_scale);
    m_phase->setText(phaseName(phase.index));
    m_light->setText(
        i18n::tr(
            "control-center.weather.moon.illumination", "percent",
            static_cast<int>(std::lround(phase.illuminated * 100))
        )
    );
    m_nextPhase->setText(phaseName(phase.nextIndex));
    const auto offset = seconds{weather ? weather->utcOffsetSeconds : 0};
    const auto next = system_clock::to_time_t(phase.next + offset);
    std::tm date{};
    if (weather) {
      gmtime_r(&next, &date);
    } else {
      localtime_r(&next, &date);
    }
    m_nextDate->setText(formatStrftime("%a, %b %d", date));

    const auto local = now + offset;
    const auto dateIso = std::format("{:%F}", floor<days>(local));
    if (!weather) {
      m_daylight->setVisible(false);
      return;
    }
    const auto today = std::ranges::find(weather->forecastDays, dateIso, &WeatherForecastDay::dateIso);
    if (today == weather->forecastDays.end()) {
      m_daylight->setVisible(false);
      return;
    }
    const auto rise = minutesOfDay(today->sunriseIso);
    const auto set = minutesOfDay(today->sunsetIso);
    if (!rise || !set || *set <= *rise) {
      m_daylight->setVisible(false);
      return;
    }
    const int duration = *set - *rise;
    const auto minute = duration_cast<minutes>(local - floor<days>(local)).count();
    m_arc.draw(renderer, daylightArc(static_cast<double>(minute - *rise) / duration), kArcHeight * m_scale * 400 / 60);
    m_sunrise->setText(formatIsoTime(today->sunriseIso, timeFormat));
    m_sunset->setText(formatIsoTime(today->sunsetIso, timeFormat));
    m_duration->setText(i18n::tr("control-center.weather.daylight", "hours", duration / 60, "minutes", duration % 60));
    m_daylight->setVisible(true);
  }
} // namespace control_center
