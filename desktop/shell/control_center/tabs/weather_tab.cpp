#include "shell/control_center/tabs/weather_tab.h"

#include "config/config_service.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "render/animation/animation.h"
#include "render/animation/animation_manager.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/tooltip_content.h"
#include "shell/panel/panel_manager.h"
#include "shell/render/weather_effect_node.h"
#include "system/weather_service.h"
#include "time/time_format.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/scroll_view.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

using namespace control_center;

namespace {

  constexpr Logger kLog("weather_tab");

  // POLLEN_DESKTOP_WEATHER_EFFECT=sun|snow|rain|cloud|fog|stars forces that effect regardless of the
  // current weather and the effects setting, for testing the shaders.
  std::optional<WeatherEffectType> weatherEffectOverride() {
    static const std::optional<WeatherEffectType> value = [] -> std::optional<WeatherEffectType> {
      const char* env = std::getenv("POLLEN_DESKTOP_WEATHER_EFFECT");
      if (env == nullptr || env[0] == '\0') {
        return std::nullopt;
      }
      static constexpr std::array<std::pair<std::string_view, WeatherEffectType>, 6> kNames = {{
          {"sun", WeatherEffectType::Sun},
          {"snow", WeatherEffectType::Snow},
          {"rain", WeatherEffectType::Rain},
          {"cloud", WeatherEffectType::Cloud},
          {"fog", WeatherEffectType::Fog},
          {"stars", WeatherEffectType::Stars},
      }};
      const std::string_view name(env);
      for (const auto& [key, type] : kNames) {
        if (key == name) {
          return type;
        }
      }
      kLog.warn("ignoring POLLEN_DESKTOP_WEATHER_EFFECT={}: expected sun, snow, rain, cloud, fog, or stars", name);
      return std::nullopt;
    }();
    return value;
  }

  constexpr auto kHighGlyph = "caret-up-filled";
  constexpr auto kLowGlyph = "caret-down-filled";
  constexpr float kTemperatureSize = Style::fontSizeHeader * 2.7F;
  constexpr float kCurrentGlyphSize = Style::controlHeightLg * 2.0F;

  // How much to dim the weather effect's background scrim for text contrast.
  constexpr float kWeatherScrimAlpha = 0.55F;

} // namespace

WeatherTab::WeatherTab(WeatherService* weather, ConfigService* config) : m_weather(weather), m_config(config) {}

std::unique_ptr<Flex> WeatherTab::create() {
  auto scroll = ui::scrollView(
      {.out = &m_view.scroll,
       .contentScale = contentScale(),
       .viewportPaddingH = 0,
       .viewportPaddingV = 0,
       .flexGrow = 1.0F}
  );
  auto* content = scroll->content();
  content->setDirection(FlexDirection::Horizontal);
  content->setAlign(FlexAlign::Stretch);
  content->setGap(scaled(Style::spaceLg));
  content->addChild(createCurrent());
  content->addChild(ui::separator({.out = &m_view.divider, .orientation = SeparatorOrientation::VerticalRule}));
  content->addChild(createForecast());
  return ui::column({.out = &m_view.root, .align = FlexAlign::Stretch}, std::move(scroll));
}

std::unique_ptr<Flex> WeatherTab::createCurrent() {
  const float scale = contentScale();
  const float small = scaled(Style::spaceSm);
  const float gap = scaled(Style::spaceMd);
  const auto primary = colorSpecFromRole(ColorRole::Primary);
  const auto muted = colorSpecFromRole(ColorRole::OnSurfaceVariant);
  auto currentCard = ui::column(
      {.out = &m_view.current,
       .align = FlexAlign::Center,
       .paddingV = small,
       .paddingH = scaled(Style::spaceLg + Style::spaceXs),
       .clipChildren = true,
       .flexGrow = 1.0F}
  );

  auto effectNode = std::make_unique<WeatherEffectNode>();
  effectNode->setParticipatesInLayout(false);
  effectNode->setZIndex(-1);
  effectNode->setVisible(false);
  effectNode->setRadius(Style::scaledRadiusXl(scale));
  m_view.effect = static_cast<WeatherEffectNode*>(currentCard->addChild(std::move(effectNode)));

  // Same zIndex as the effect (-1, behind the layout content at 0) but added after it, so
  // stable insertion order keeps it painted on top of the effect and below the text.
  auto scrimNode = ui::box(
      {.fill = colorSpecFromRole(ColorRole::Surface, kWeatherScrimAlpha),
       .styleRadius = Style::radiusXl,
       .styleRadiusScale = scale,
       .visible = false,
       .participatesInLayout = false}
  );
  scrimNode->setZIndex(-1);
  m_view.scrim = static_cast<Box*>(currentCard->addChild(std::move(scrimNode)));

  const auto temperature = [&](Label** value, const char* glyph, ColorRole role, FontWeight weight) {
    const auto color = colorSpecFromRole(role);
    return ui::row(
        {.align = FlexAlign::Center},
        ui::glyph({.glyph = glyph, .glyphSize = scaled(Style::baseGlyphSize), .color = color}),
        ui::label(
            {.out = value,
             .font = {.size = scaled(Style::fontSizeBody), .weight = weight},
             .color = color,
             .maxLines = 1}
        )
    );
  };
  auto conditions = ui::row(
      {.align = FlexAlign::Center, .gap = gap, .flexGrow = 1.0F},
      ui::glyph(
          {.out = &m_view.glyph, .glyph = "weather-cloud", .glyphSize = scaled(kCurrentGlyphSize), .color = primary}
      ),
      ui::column(
          {.align = FlexAlign::Stretch, .gap = scaled(Style::spaceXs), .flexGrow = 1.0F},
          ui::row(
              {.out = &m_view.place, .align = FlexAlign::Center, .gap = scaled(Style::spaceXs)},
              ui::glyph({.glyph = "map-pin", .glyphSize = scaled(Style::baseGlyphSize), .color = primary}),
              ui::label(
                  {.out = &m_view.location,
                   .font = {.size = scaled(Style::fontSizeBody), .weight = FontWeight::SemiBold},
                   .maxLines = 1,
                   .flexGrow = 1.0F}
              )
          ),
          ui::label(
              {.out = &m_view.temperature,
               .font = {.size = scaled(kTemperatureSize), .weight = FontWeight::Bold},
               .maxLines = 1}
          ),
          ui::row(
              {.out = &m_view.summary, .align = FlexAlign::Center, .gap = small},
              ui::label(
                  {.out = &m_view.condition,
                   .font = {.size = scaled(Style::fontSizeTitle), .weight = FontWeight::SemiBold},
                   .maxLines = 1}
              ),
              ui::row(
                  {.out = &m_view.highLow, .align = FlexAlign::Center, .gap = small},
                  temperature(&m_view.high, kHighGlyph, ColorRole::Primary, FontWeight::SemiBold),
                  temperature(&m_view.low, kLowGlyph, ColorRole::OnSurfaceVariant, FontWeight::Normal)
              )
          ),
          ui::label({.out = &m_view.status, .font = {.size = scaled(Style::fontSizeCaption)}, .maxLines = 1})
      )
  );
  currentCard->addChild(std::move(conditions));

  auto prompt = ui::column(
      {.out = &m_view.prompt, .align = FlexAlign::Center, .justify = FlexJustify::Center, .gap = gap, .flexGrow = 1.0F},
      ui::glyph({.glyph = "weather-cloud-sun", .glyphSize = scaled(kCurrentGlyphSize), .color = primary}),
      ui::label(
          {.out = &m_view.promptTitle, .font = {.size = scaled(Style::fontSizeHeader), .weight = FontWeight::SemiBold}}
      ),
      ui::label(
          {.out = &m_view.promptBody,
           .font = {.size = scaled(Style::fontSizeBody)},
           .color = muted,
           .maxLines = 2,
           .textAlign = TextAlign::Center}
      ),
      ui::button(
          {.out = &m_view.settings,
           .text = i18n::tr("control-center.weather.open-settings"),
           .glyph = "map-pin",
           .font = TextFont{.size = scaled(Style::fontSizeBody)},
           .controlHeight = scaled(Style::controlHeight),
           .onClick = [] { PanelManager::instance().openSettingsWindow("general"); }}
      )
  );

  auto metric = [&](WeatherMetric id, std::string icon, std::string title) {
    auto& item = m_view.metric(id);
    Glyph* glyph = nullptr;
    Label* caption = nullptr;
    auto content = ui::row(
        {.align = FlexAlign::Center,
         .gap = small,
         .padding = small,
         .styleRadius = Style::radiusMd,
         .styleRadiusScale = scale,
         .flexGrow = 1.0F},
        ui::glyph({.out = &glyph, .glyph = std::move(icon), .glyphSize = scaled(kRowGlyphSize), .color = primary}),
        ui::column(
            {.align = FlexAlign::Stretch, .gap = scaled(kCompactTextGap), .flexGrow = 1.0F},
            ui::label(
                {.out = &caption,
                 .text = std::move(title),
                 .font = {.size = scaled(Style::fontSizeCaption)},
                 .color = muted,
                 .maxLines = 1}
            ),
            ui::label(
                {.out = &item.value,
                 .font = {.size = scaled(Style::fontSizeTitle), .weight = FontWeight::SemiBold},
                 .maxLines = 2}
            )
        ),
        ui::glyph(
            {.out = &item.chevron, .glyph = "chevron-down", .glyphSize = scaled(Style::baseGlyphSize), .color = muted}
        )
    );
    auto button = ui::actionItem(
        std::move(content), [this, id] { selectMetric(m_view.selected == id ? std::nullopt : std::optional{id}); },
        {.style = {.scale = scale},
         .parts =
             {{glyph, ColorRole::Primary},
              {caption, ColorRole::OnSurfaceVariant},
              {item.value},
              {item.chevron, ColorRole::OnSurfaceVariant}},
         .requestRedraw = [] { PanelManager::instance().requestRedraw(); }}
    );
    // Keep the open reading as the Enter target until focus moves to another control.
    button->setRetainsFocusOnPointerRelease(true);
    item.button = button.get();
    return button;
  };
  auto details = ui::column(
      {.out = &m_view.details, .align = FlexAlign::Stretch, .gap = small}, ui::separator({}),
      ui::row(
          {.gap = gap},
          metric(WeatherMetric::FeelsLike, "temperature", i18n::tr("control-center.weather.details.feels-like")),
          metric(WeatherMetric::Wind, "wind", i18n::tr("control-center.weather.details.wind"))
      ),
      ui::row(
          {.gap = gap}, metric(WeatherMetric::Humidity, "droplet", i18n::tr("control-center.weather.details.humidity")),
          metric(WeatherMetric::UvIndex, "sun", i18n::tr("control-center.weather.details.uv-index"))
      ),
      ui::separator({})
  );
  auto sky = m_view.sky.create(scale);
  m_view.skyView = sky.get();
  return ui::column(
      {.align = FlexAlign::Stretch, .gap = gap, .flexGrow = 1.12F}, std::move(currentCard), std::move(prompt),
      std::move(details), std::move(sky), m_view.hourly.create(scale)
  );
}

void WeatherTab::selectMetric(std::optional<WeatherMetric> metric) {
  const bool switching = m_view.selected && metric;
  if (m_view.selected) {
    auto& item = m_view.metric(*m_view.selected);
    item.button->setChosen(false);
    item.chevron->setGlyph("chevron-down");
  }
  m_view.selected = metric;
  if (metric) {
    auto& item = m_view.metric(*metric);
    item.button->setChosen(true);
    item.chevron->setGlyph("chevron-up");
  }

  auto* sky = m_view.skyView;
  auto* detail = m_view.hourly.root;
  detail->setVisible(true);
  const auto fade = [sky, detail, switching](float progress) {
    sky->setOpacity(switching ? 0.0F : 1.0F - progress);
    detail->setOpacity(progress);
    if (progress == 0.0F && !switching) {
      detail->setVisible(false);
    }
    PanelManager::instance().requestRedraw();
  };
  const float target = metric ? 1.0F : 0.0F;
  if (auto* animations = detail->animationManager()) {
    animations->cancelForOwner(detail);
    if (switching) {
      fade(0);
    }
    animations->animate(detail->opacity(), target, Style::animNormal, Easing::EaseInOutQuad, fade, {}, detail);
    PanelManager::instance().requestFrameTick();
  } else {
    fade(target);
  }
  PanelManager::instance().refresh();
}

std::unique_ptr<Flex> WeatherTab::createForecast() {
  const float scale = contentScale();
  const float gap = scaled(Style::spaceSm);
  auto forecastColumn = ui::column(
      {.out = &m_view.forecast, .align = FlexAlign::Stretch, .gap = gap, .clipChildren = true, .flexGrow = 1.0F}
  );
  forecastColumn->addChild(
      ui::segmented({
          .out = &m_view.picker,
          .options =
              std::vector<ui::SegmentedOption>{
                  {.label = i18n::tr("control-center.weather.forecast-view.daily")},
                  {.label = i18n::tr("control-center.weather.forecast-view.hourly")},
              },
          .selectedIndex = static_cast<std::size_t>(m_forecastView),
          .fontSize = Style::fontSizeCaption,
          .scale = scale,
          .compact = true,
          .surfaceOpacity = panelCardOpacity(),
          .equalSegmentWidths = true,
          .onChange = [this](std::size_t idx) {
            const ForecastView nextView = idx == 1 ? ForecastView::Hourly : ForecastView::Daily;
            if (m_forecastView == nextView) {
              return;
            }
            beginForecastSlideOut(nextView);
          },
      })
  );

  forecastColumn->addChild(
      ui::label(
          {.out = &m_view.emptyForecast,
           .text = i18n::tr("control-center.weather.forecast-unavailable"),
           .font = {.size = scaled(Style::fontSizeBody)},
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
           .maxLines = 2,
           .textAlign = TextAlign::Center}
      )
  );
  auto rows = ui::column({.out = &m_view.rows, .align = FlexAlign::Stretch, .flexGrow = 1.0F});
  const auto muted = colorSpecFromRole(ColorRole::OnSurfaceVariant);
  const auto reading = [&](Glyph** icon, Label** value, bool leading) {
    const auto color = leading ? colorSpecFromRole(ColorRole::OnSurface) : muted;
    return ui::row(
        {.align = FlexAlign::Center, .justify = FlexJustify::End, .minWidth = scaled(Style::fontSizeBody * 4.5F)},
        ui::glyph(
            {.out = icon,
             .glyph = leading ? kHighGlyph : kLowGlyph,
             .glyphSize = scaled(Style::baseGlyphSize),
             .color = color}
        ),
        ui::label(
            {.out = value,
             .font =
                 {.size = scaled(leading ? Style::fontSizeTitle : Style::fontSizeBody),
                  .weight = leading ? FontWeight::SemiBold : FontWeight::Normal},
             .color = color,
             .maxLines = 1,
             .textAlign = TextAlign::Start}
        )
    );
  };
  for (auto& day : m_view.forecastRows) {
    auto row = ui::row(
        {.out = &day.row, .align = FlexAlign::Center, .gap = gap, .flexGrow = 1.0F},
        ui::glyph({.out = &day.glyph, .glyph = "weather-cloud", .glyphSize = scaled(Style::controlHeightSm)}),
        ui::column(
            {.align = FlexAlign::Stretch, .gap = scaled(kCompactTextGap), .flexGrow = 1.0F},
            ui::label(
                {.out = &day.time,
                 .font = {.size = scaled(Style::fontSizeBody), .weight = FontWeight::SemiBold},
                 .maxLines = 1}
            ),
            ui::label(
                {.out = &day.condition, .font = {.size = scaled(Style::fontSizeCaption)}, .color = muted, .maxLines = 1}
            )
        ),
        reading(&day.leadIcon, &day.leadValue, true), reading(&day.endIcon, &day.endValue, false)
    );
    auto hit = ui::inputArea({});
    hit->setAcceptedButtons(0);
    hit->setParticipatesInLayout(false);
    hit->setZIndex(2);
    day.hit = static_cast<InputArea*>(row->addChild(std::move(hit)));
    rows->addChild(std::move(row));
    if (&day != &m_view.forecastRows.back()) {
      rows->addChild(ui::separator({.out = &day.separator, .thickness = scaled(Style::borderWidth)}));
    }
  }
  forecastColumn->addChild(std::move(rows));
  return forecastColumn;
}

void WeatherTab::cancelForecastSlide() {
  const bool wasAnimating = m_forecastSlideAnimId != 0;
  if (wasAnimating && m_view.forecast != nullptr) {
    AnimationManager* animations = m_view.forecast->animationManager();
    if (animations != nullptr) {
      animations->cancel(m_forecastSlideAnimId);
    }
    m_forecastSlideAnimId = 0;
  }
  m_startForecastSlideIn = false;
  if (wasAnimating && m_view.rows != nullptr) {
    m_view.rows->setPosition(m_forecastRowsBaseX, m_forecastRowsBaseY);
    m_view.rows->setOpacity(1.0F);
  }
}

void WeatherTab::applyForecastSlide(float progress, bool slidingIn) {
  if (m_view.rows == nullptr || m_view.forecast == nullptr) {
    return;
  }

  const float travel = m_view.forecast->width();
  if (travel <= 0.0F) {
    return;
  }

  const auto direction = static_cast<float>(m_forecastSlideDirection);
  const float baseX = m_forecastRowsBaseX;
  const float baseY = m_forecastRowsBaseY;
  if (slidingIn) {
    m_view.rows->setPosition(baseX + direction * travel * (1.0F - progress), baseY);
    m_view.rows->setOpacity(0.7F + 0.3F * progress);
  } else {
    m_view.rows->setPosition(baseX - direction * travel * progress, baseY);
    m_view.rows->setOpacity(1.0F - 0.3F * progress);
  }
}

void WeatherTab::beginForecastSlideOut(ForecastView nextView) {
  cancelForecastSlide();

  AnimationManager* animations = m_view.forecast != nullptr ? m_view.forecast->animationManager() : nullptr;
  if (animations == nullptr || m_view.rows == nullptr) {
    m_forecastView = nextView;
    PanelManager::instance().refresh();
    return;
  }

  m_forecastRowsBaseX = m_view.rows->x();
  m_forecastRowsBaseY = m_view.rows->y();
  m_forecastSlideDirection = nextView == ForecastView::Hourly ? 1 : -1;
  m_pendingForecastView = nextView;

  PanelManager::instance().requestFrameTick();
  m_forecastSlideAnimId = animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animFast), Easing::EaseOutCubic,
      [this](float progress) {
        applyForecastSlide(progress, false);
        PanelManager::instance().requestRedraw();
      },
      [this] {
        m_forecastSlideAnimId = 0;
        m_forecastView = m_pendingForecastView;
        m_startForecastSlideIn = true;
        PanelManager::instance().refresh();
      },
      m_view.forecast
  );
}

void WeatherTab::beginForecastSlideIn() {
  AnimationManager* animations = m_view.forecast != nullptr ? m_view.forecast->animationManager() : nullptr;
  if (animations == nullptr || m_view.rows == nullptr) {
    return;
  }

  applyForecastSlide(0.0F, true);
  PanelManager::instance().requestFrameTick();
  m_forecastSlideAnimId = animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animFast), Easing::EaseOutCubic,
      [this](float progress) {
        applyForecastSlide(progress, true);
        PanelManager::instance().requestRedraw();
      },
      [this] {
        m_forecastSlideAnimId = 0;
        if (m_view.rows != nullptr) {
          m_view.rows->setPosition(m_forecastRowsBaseX, m_forecastRowsBaseY);
          m_view.rows->setOpacity(1.0F);
        }
      },
      m_view.forecast
  );
}

void WeatherTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (!m_view.root || m_forecastSlideAnimId != 0) {
    return;
  }
  // Keep the two columns aligned, scrolling only when their text needs more than the available height.
  m_view.scroll->content()->setMinHeight(bodyHeight);
  const bool measureColumns = m_view.scroll->width() != contentWidth || m_view.current->width() <= 0.0F;
  m_view.root->setSize(contentWidth, bodyHeight);
  if (m_view.current->visible()) {
    if (measureColumns) {
      m_view.root->layout(renderer);
    }
    const auto& card = *m_view.current;
    const float available =
        card.width() - card.paddingLeft() - card.paddingRight() - m_view.glyph->width() - scaled(Style::spaceMd);
    // Stack before centering so a wrapped high/low pair doesn't reserve the full row width.
    const float inlineGap = scaled(Style::spaceSm);
    const float conditionWidth = renderer.measureText(m_view.condition->text(), m_view.condition->font()).width;
    const bool stack = m_view.highLow->visible()
        && conditionWidth + inlineGap + m_view.highLow->measure(renderer, {}).width > available;
    m_view.summary->setDirection(stack ? FlexDirection::Vertical : FlexDirection::Horizontal);
    m_view.summary->setAlign(stack ? FlexAlign::Start : FlexAlign::Center);
    m_view.summary->setGap(stack ? scaled(kCompactTextGap) : inlineGap);

    // Measure the full value before ellipsizing so even three-digit temperatures keep their unit.
    const float size = scaled(stack && m_view.status->visible() ? Style::fontSizeHeader * 2.0F : kTemperatureSize);
    const float natural =
        renderer.measureText(m_view.temperature->text(), {.size = size, .weight = FontWeight::Bold}).width;
    if (available > 0 && natural > 0) {
      m_view.temperature->setFontSize(size * std::min(1.0F, available / natural));
    }
  }
  m_view.root->layout(renderer);
  // Anchor hourly details to the sky so switching metrics never resizes the panel.
  if (m_view.hourly.root->visible()) {
    m_view.hourly.layout(renderer, *m_view.skyView);
  }
  m_view.effect->setFrameSize(m_view.current->width(), m_view.current->height());
  m_view.scrim->setFrameSize(m_view.current->width(), m_view.current->height());
  for (const auto& item : m_view.forecastRows) {
    if (!item.row->visible()) {
      continue;
    }
    item.hit->setSize(item.row->width(), item.row->height());
  }

  if (m_startForecastSlideIn) {
    m_startForecastSlideIn = false;
    if (m_view.rows != nullptr) {
      m_forecastRowsBaseX = m_view.rows->x();
      m_forecastRowsBaseY = m_view.rows->y();
    }
    beginForecastSlideIn();
  }
}

bool WeatherTab::hasConditions() const { return m_weather && m_weather->locationConfigured() && m_weather->hasData(); }

void WeatherTab::setActive(bool active) {
  if (active) {
    m_clockTimer.startRepeating(std::chrono::minutes(1), [] {
      PanelManager::instance().refreshPanel("control-center");
    });
  } else {
    m_clockTimer.stop();
    cancelForecastSlide();
  }
}

void WeatherTab::onClose() {
  setActive(false);
  hideEffect();
  m_view = {};
}

void WeatherTab::doUpdate(Renderer& renderer) {
  if (!m_view.root) {
    return;
  }
  const auto* shell = m_config ? &m_config->config().shell : nullptr;
  const char* timeFormat = shell && !shell->timeFormat.empty() ? shell->timeFormat.c_str() : "%H:%M";
  const bool ready = hasConditions();
  m_view.current->setVisible(ready);
  m_view.details->setVisible(ready);
  m_view.divider->setVisible(ready);
  m_view.forecast->setVisible(ready);
  m_view.prompt->setVisible(!ready);
  m_view.skyView->setMinHeight(ready ? scaled(Style::controlHeightLg * 3) : 0);
  m_view.sky.update(renderer, ready ? &m_weather->snapshot() : nullptr, timeFormat);
  if (!ready) {
    if (m_view.selected) {
      selectMetric(std::nullopt);
    }
    hideEffect();
    const bool located = m_weather && m_weather->locationConfigured();
    const bool loading = located && m_weather->loading();
    m_view.promptTitle->setText(
        !located      ? i18n::tr("control-center.weather.no-location-title")
            : loading ? i18n::tr("control-center.weather.fetching")
                      : i18n::tr("control-center.weather.data-unavailable")
    );
    m_view.promptBody->setText(
        i18n::tr(located ? "control-center.weather.unavailable-body" : "control-center.weather.no-location-body")
    );
    m_view.promptBody->setVisible(!loading);
    m_view.settings->setVisible(!loading);
    return;
  }

  const auto& snapshot = m_weather->snapshot();
  const auto& current = snapshot.current;
  const bool imperial = m_weather->useImperial();
  const bool showLocation = !shell || shell->showLocation;
  m_view.glyph->setGlyph(WeatherService::glyphForCode(current.weatherCode, current.isDay));
  m_view.temperature->setText(m_weather->temperatureLabel(current.temperatureC));
  m_view.condition->setText(WeatherService::descriptionForCode(current.weatherCode));
  m_view.place->setVisible(showLocation);
  if (showLocation) {
    const auto location =
        snapshot.locationName.empty() ? i18n::tr("location.locations.current") : snapshot.locationName;
    m_view.location->setText(location);
    const auto elevation =
        std::format("{:.0f} {}", imperial ? snapshot.elevationM * 3.28084 : snapshot.elevationM, imperial ? "ft" : "m");
    const auto& zone = snapshot.timezoneAbbreviation.empty() ? snapshot.timezone : snapshot.timezoneAbbreviation;
    m_view.location->setTooltip(location + "\n" + (zone.empty() ? elevation : zone + "  ·  " + elevation));
  } else {
    m_view.location->clearTooltip();
  }
  m_view.status->setVisible(m_weather->loading() || !m_weather->error().empty());
  m_view.status->setText(
      i18n::tr(m_weather->loading() ? "control-center.weather.refreshing" : "control-center.weather.cached")
  );
  m_view.metric(WeatherMetric::FeelsLike)
      .value->setText(current.apparentTemperatureC ? m_weather->temperatureLabel(*current.apparentTemperatureC) : "—");
  m_view.metric(WeatherMetric::Wind)
      .value->setText(m_weather->windLabel(current.windSpeedKmh, current.windDirectionDeg));
  m_view.metric(WeatherMetric::Humidity).value->setText(std::format("{}%", current.relativeHumidityPercent));
  m_view.metric(WeatherMetric::UvIndex).value->setText(std::format("{:.1f}", current.uvIndex));
  m_view.picker->setSelectedIndex(static_cast<std::size_t>(m_forecastView));
  syncForecast(renderer, snapshot, timeFormat);

  if (m_view.effect != nullptr) {
    const WeatherEffectType newEffect = weatherEffectOverride().value_or(
        m_weather->effectsEnabled() ? effectForWeatherCode(snapshot.current.weatherCode, snapshot.current.isDay)
                                    : WeatherEffectType::None
    );
    if (newEffect != m_activeEffect) {
      m_activeEffect = newEffect;
      m_shaderTime = 0.0F;
      m_rainDrops.reset();
      m_snowFlakes.reset();
    }
    m_view.effect->setEffectType(m_activeEffect);
    m_view.effect->setBgColor(colorForRole(ColorRole::Surface));
    m_view.effect->setAccentColor(colorForRole(ColorRole::OnSurfaceVariant));
    m_view.effect->setRadius(Style::scaledRadiusXl(contentScale()));
    m_view.effect->setVisible(m_activeEffect != WeatherEffectType::None);
    if (m_view.scrim != nullptr) {
      m_view.scrim->setVisible(m_activeEffect != WeatherEffectType::None);
    }
  }
}

void WeatherTab::syncForecast(Renderer& renderer, const WeatherSnapshot& snapshot, const char* timeFormat) {
  using namespace std::chrono;
  const auto now = system_clock::now() + seconds{snapshot.utcOffsetSeconds};
  const auto today = std::format("{:%F}", floor<days>(now));
  const auto thisHour = std::format("{:%FT%H}", floor<hours>(now));
  auto daysAhead = std::span{snapshot.forecastDays};
  auto hoursAhead = std::span{snapshot.forecastHours};
  while (!daysAhead.empty() && daysAhead.front().dateIso < today) {
    daysAhead = daysAhead.subspan(1);
  }
  while (!hoursAhead.empty() && hoursAhead.front().timeIso.compare(0, thisHour.size(), thisHour) < 0) {
    hoursAhead = hoursAhead.subspan(1);
  }
  for (std::size_t i = 0; i < m_view.metrics.size(); ++i) {
    const auto id = static_cast<WeatherMetric>(i);
    auto& item = m_view.metrics[i];
    const bool available = WeatherDetails::available(id, hoursAhead);
    item.button->setEnabled(available);
    item.chevron->setVisible(available);
    if (m_view.selected == id && !available) {
      selectMetric(std::nullopt);
    }
  }
  if (m_view.selected) {
    m_view.hourly.update(renderer, *m_view.selected, *m_weather, hoursAhead, timeFormat);
  }
  const auto degrees = [this](double celsius) {
    return std::format("{}°", std::lround(m_weather->displayTemperature(celsius)));
  };
  const bool hasToday = !daysAhead.empty() && daysAhead.front().dateIso == today;
  m_view.highLow->setVisible(hasToday);
  if (hasToday) {
    m_view.high->setText(degrees(daysAhead.front().temperatureMaxC));
    m_view.low->setText(degrees(daysAhead.front().temperatureMinC));
  }
  const bool daily = m_forecastView == ForecastView::Daily;
  const auto count = std::min(kForecastRowCount, daily ? daysAhead.size() : hoursAhead.size());
  m_view.emptyForecast->setVisible(count == 0);
  m_view.rows->setVisible(count != 0);

  // Keep the glyphs aligned and place any spare width after the reading, even for 0% next to 100%.
  float leadWidth = 0;
  float endWidth = 0;
  const auto setReading = [&](Label& label, std::string_view text, float& width) {
    width = std::max(width, renderer.measureText(text, label.font()).width);
    label.setText(text);
  };

  for (std::size_t i = 0; i < kForecastRowCount; ++i) {
    auto& item = m_view.forecastRows[i];
    item.row->setVisible(i < count);
    if (item.separator) {
      item.separator->setVisible(i + 1 < count);
    }
    if (i >= count) {
      continue;
    }
    item.leadIcon->setVisible(daily);
    item.endIcon->setGlyph(daily ? kLowGlyph : "droplet");
    item.endIcon->setColor(colorSpecFromRole(daily ? ColorRole::OnSurfaceVariant : ColorRole::Secondary));
    if (daily) {
      const auto& day = daysAhead[i];
      const auto condition = WeatherService::descriptionForCode(day.weatherCode);
      item.glyph->setGlyph(WeatherService::glyphForCode(day.weatherCode, true));
      item.glyph->setColor(colorSpecFromRole(ColorRole::Primary));
      item.time->setText(
          day.dateIso == today ? i18n::tr("control-center.weather.today") : formatIsoTime(day.dateIso + "T12:00", "%A")
      );
      item.condition->setText(condition);
      setReading(*item.leadValue, degrees(day.temperatureMaxC), leadWidth);
      setReading(*item.endValue, degrees(day.temperatureMinC), endWidth);
      item.hit->setTooltip(
          std::vector<TooltipRow>{
              {i18n::tr("control-center.weather.daily.tooltip.condition"), condition},
              {i18n::tr("control-center.weather.daily.tooltip.low"), m_weather->temperatureLabel(day.temperatureMinC)},
              {i18n::tr("control-center.weather.daily.tooltip.high"), m_weather->temperatureLabel(day.temperatureMaxC)},
              {i18n::tr("control-center.weather.daily.tooltip.sunrise"),
               day.sunriseIso.empty() ? "—" : formatIsoTime(day.sunriseIso, timeFormat)},
              {i18n::tr("control-center.weather.daily.tooltip.sunset"),
               day.sunsetIso.empty() ? "—" : formatIsoTime(day.sunsetIso, timeFormat)}
          }
      );
    } else {
      const auto& hour = hoursAhead[i];
      const auto condition = WeatherService::descriptionForCode(hour.weatherCode);
      const auto rain = std::format("{}%", hour.precipitationProbabilityPercent);
      item.glyph->setGlyph(WeatherService::glyphForCode(hour.weatherCode, hour.isDay));
      item.glyph->setColor(colorSpecFromRole(hour.isDay ? ColorRole::Primary : ColorRole::Secondary));
      item.time->setText(formatIsoTime(hour.timeIso, timeFormat));
      item.condition->setText(condition);
      item.leadValue->setText(degrees(hour.temperatureC));
      setReading(*item.endValue, rain, endWidth);
      item.hit->setTooltip(
          std::vector<TooltipRow>{
              {i18n::tr("control-center.weather.hourly.tooltip.condition"), condition},
              {i18n::tr("control-center.weather.hourly.tooltip.rain"), rain},
              {i18n::tr("control-center.weather.hourly.tooltip.humidity"),
               std::format("{}%", hour.relativeHumidityPercent)},
              {i18n::tr("control-center.weather.hourly.tooltip.wind"),
               m_weather->windLabel(hour.windSpeedKmh, hour.windDirectionDeg)}
          }
      );
    }
  }
  for (const auto& item : std::span{m_view.forecastRows}.first(count)) {
    item.leadValue->setMinWidth(leadWidth);
    item.endValue->setMinWidth(endWidth);
  }
}

void WeatherTab::hideEffect() {
  m_activeEffect = WeatherEffectType::None;
  m_shaderTime = 0.0F;
  m_rainDrops.reset();
  m_snowFlakes.reset();
  if (m_view.effect != nullptr) {
    m_view.effect->setEffectType(WeatherEffectType::None);
    m_view.effect->setVisible(false);
  }
  if (m_view.scrim != nullptr) {
    m_view.scrim->setVisible(false);
  }
}

void WeatherTab::onFrameTick(float deltaMs, Renderer& renderer) {
  if (m_view.effect == nullptr || !m_view.effect->visible() || m_activeEffect == WeatherEffectType::None) {
    return;
  }
  const float deltaSeconds = deltaMs * 0.001F;
  m_shaderTime += deltaSeconds;
  m_view.effect->setTime(m_shaderTime);

  if (m_activeEffect == WeatherEffectType::Rain) {
    m_rainDrops.update(deltaSeconds);
    m_view.effect->setParticles(renderer.textureManager(), m_rainDrops.particles());
  } else if (m_activeEffect == WeatherEffectType::Snow) {
    m_snowFlakes.update(deltaSeconds);
    m_view.effect->setParticles(renderer.textureManager(), m_snowFlakes.particles());
  }
}

WeatherEffectType WeatherTab::effectForWeatherCode(std::int32_t code, bool isDay) {
  if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) {
    return WeatherEffectType::Rain;
  }
  if ((code >= 71 && code <= 77) || (code >= 85 && code <= 86)) {
    return WeatherEffectType::Snow;
  }
  if (code == 3) {
    return WeatherEffectType::Cloud;
  }
  if (code >= 40 && code <= 49) {
    return WeatherEffectType::Fog;
  }
  if (code <= 2 && isDay) {
    return WeatherEffectType::Sun;
  }
  if (code <= 2 && !isDay) {
    return WeatherEffectType::Stars;
  }
  // Interim stand-in: thunderstorms have no dedicated lightning effect yet, and
  // a flat None card is strictly worse than the closest visual approximation.
  if (code >= 95 && code <= 99) {
    return WeatherEffectType::Rain;
  }
  return WeatherEffectType::None;
}
