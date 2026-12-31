#include "shell/control_center/tabs/home_tab.h"

#include "calendar/calendar_service.h"
#include "config/config_service.h"
#include "dbus/mpris/mpris_art.h"
#include "dbus/mpris/mpris_service.h"
#include "dbus/upower/upower_service.h"
#include "i18n/i18n.h"
#include "pipewire/pipewire_service.h"
#include "pollen-desktop-ipc/audio.h"
#include "pollen-desktop-ipc/commands.h"
#include "render/animation/animation_manager.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "shell/panel/panel_manager.h"
#include "shell/profile/avatar_path.h"
#include "shell/session/session_action_runner.h"
#include "shell/wallpaper/wallpaper.h"
#include "system/distro_info.h"
#include "system/system_monitor_service.h"
#include "system/weather_service.h"
#include "time/time_format.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/controls/scroll_view.h"
#include "ui/split_pane_focus.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>

namespace {
  constexpr float kAvatarSize = Style::controlHeightLg;
  constexpr float kColumnInset = Style::panelPadding * 0.5F;
  constexpr float kArtworkSize = Style::controlHeightLg + Style::spaceLg;
  // The link rows and the media card share this inset, so their icons line up with the artwork.
  constexpr float kCardInset = Style::spaceMd;

  void openView(std::string_view tab) { PanelManager::instance().showPanel("control-center", {.context = tab}); }

  using control_center::iconButton;

  std::unique_ptr<Label>
  line(Label** out, float size, FontWeight weight = FontWeight::Normal, ColorRole color = ColorRole::OnSurface) {
    return ui::label(
        {.out = out,
         .font = {.size = size, .weight = weight},
         .color = colorSpecFromRole(color),
         .maxLines = 1,
         .flexGrow = 1.0F}
    );
  }

  std::string percent(double value) { return std::format("{:.0f}%", value); }
} // namespace

InputArea* HomeTab::link(Flex& row, std::string_view tab, std::vector<ItemPart> parts, ColorSpec restFill) {
  return visible(tab) ? &link(row, [tab] { openView(tab); }, std::move(parts), restFill) : nullptr;
}

// Put one focusable hit target over the whole summary, including its chevron.
InputArea& HomeTab::link(Flex& row, std::function<void()> open, std::vector<ItemPart> parts, ColorSpec restFill) {
  row.setStyleRadius(Style::radiusLg, contentScale());
  auto& area = addActionOverlay(
      row, std::move(open),
      {.style = {.restFill = restFill, .scale = contentScale()}, .parts = std::move(parts), .requestRedraw = [] {
         PanelManager::instance().requestRedraw();
       }}
  );
  area.setZIndex(3);
  m_view.links.emplace_back(&row, &area);
  return area;
}

std::unique_ptr<Flex> HomeTab::picture(Picture& slot, const char* fallback, float size, float radius) {
  auto frame = ui::column(
      {.align = FlexAlign::Center,
       .justify = FlexJustify::Center,
       .fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh),
       .styleRadius = radius,
       .styleRadiusScale = contentScale(),
       .width = scaled(size),
       .height = scaled(size)}
  );
  frame->addChild(
      ui::glyph({.out = &slot.fallback, .glyph = fallback, .glyphSize = scaled(Style::baseGlyphSize * 1.5F)})
  );
  frame->addChild(
      ui::image(
          {.out = &slot.image,
           .fit = ImageFit::Cover,
           .styleRadius = radius,
           .styleRadiusScale = contentScale(),
           .width = scaled(size),
           .height = scaled(size),
           .participatesInLayout = false}
      )
  );
  return frame;
}

void HomeTab::Picture::load(Renderer& renderer, const std::string& path) {
  image->setSourceFile(renderer, path, {.targetSize = static_cast<int>(image->width()), .centerSquareCrop = true});
  fallback->setVisible(!image->hasImage());
}

std::unique_ptr<Flex> HomeTab::clockCard() {
  auto frame = ui::column(
      {.align = FlexAlign::Stretch,
       .padding = scaled(Style::spaceXs),
       .minHeight = scaled(2 * Style::controlHeightLg + Style::spaceSm),
       .flexGrow = 1.0F}
  );
  auto preview = ui::column(
      {.out = &m_view.preview,
       .align = FlexAlign::End,
       .justify = FlexJustify::End,
       .padding = scaled(Style::spaceMd),
       .fill = colorSpecFromRole(ColorRole::Surface),
       .styleRadius = Style::radiusLg,
       .styleRadiusScale = contentScale(),
       .flexGrow = 1.0F}
  );
  preview->addChild(
      ui::image(
          {.out = &m_view.wallpaper,
           .fit = ImageFit::Cover,
           .styleRadius = Style::radiusLg,
           .styleRadiusScale = contentScale(),
           .participatesInLayout = false}
      )
  );
  m_view.wallpaper->setScrim({
      .direction = GradientDirection::Vertical,
      .stops =
          {{{0.0F, {0, 0, 0, 0.12F}}, {0.3F, {0, 0, 0, 0.46F}}, {0.65F, {0, 0, 0, 0.4F}}, {1.0F, {0, 0, 0, 0.12F}}}},
      .enabled = true,
  });
  preview->addChild(
      ui::row(
          {.out = &m_view.wallpaperBadge,
           .align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .fill = fixedColorSpec({0, 0, 0, 0.5F}),
           .styleRadius = scaled(Style::controlHeightSm) * 0.5F,
           .width = scaled(Style::controlHeightSm),
           .height = scaled(Style::controlHeightSm)},
          ui::glyph(
              {.out = &m_view.wallpaperIcon,
               .glyphSize = scaled(control_center::kActionGlyphSize),
               .color = fixedColorSpec({1, 1, 1, 1})}
          )
      )
  );
  m_view.wallpaperBadge->setOpacity(0);
  preview->addChild(
      ui::label({
          .out = &m_view.date,
          .font = {.size = scaled(Style::fontSizeBody), .weight = FontWeight::Medium},
          .maxLines = 1,
          .baselineMode = LabelBaselineMode::InkCentered,
          .participatesInLayout = false,
      })
  );
  preview->addChild(
      ui::label({
          .out = &m_view.time,
          .font = {.weight = FontWeight::Light, .features = "pnum,kern"},
          .maxLines = 1,
          .baselineMode = LabelBaselineMode::InkCentered,
          .participatesInLayout = false,
      })
  );
  frame->addChild(std::move(preview));
  m_view.wallpaperLink = &link(
      *frame, [] { PanelManager::instance().togglePanel(std::string(pollen::desktop::ipc::cmd::wallpaperPanel)); }, {},
      colorSpecFromRole(ColorRole::Surface)
  );
  return frame;
}

std::unique_ptr<Node> HomeTab::createCard(control_center::HomeCard card) {
  const auto summary = [&](std::string_view tab, Glyph*& glyph, Label*& value, Label*& detail) {
    Glyph* arrow = nullptr;
    auto row = ui::row(
        {.align = FlexAlign::Center,
         .gap = scaled(Style::spaceMd),
         .paddingH = scaled(kCardInset),
         .minHeight = scaled(Style::controlHeightLg)},
        ui::glyph(
            {.out = &glyph,
             .glyphSize = scaled(control_center::kRowGlyphSize),
             .color = colorSpecFromRole(ColorRole::Primary)}
        ),
        ui::label(
            {.out = &value,
             .font = {.size = scaled(Style::fontSizeTitle), .weight = FontWeight::SemiBold},
             .maxLines = 1}
        ),
        line(&detail, scaled(Style::fontSizeBody), FontWeight::Normal, ColorRole::OnSurfaceVariant),
        ui::glyph({.out = &arrow, .glyph = "chevron-right", .glyphSize = scaled(Style::baseGlyphSize)})
    );
    detail->setEllipsize(TextEllipsize::End);
    link(*row, tab, {{glyph, ColorRole::Primary}, {value}, {detail, ColorRole::OnSurfaceVariant}, {arrow}});
    return row;
  };
  using enum control_center::HomeCard;
  switch (card) {
  case Clock:
    return clockCard();
  case Battery: {
    if (!visible("power") || !m_services.upower) {
      return nullptr;
    }
    auto row = summary("power", m_view.batteryGlyph, m_view.batteryPercent, m_view.batteryDetail);
    m_view.batteryRow = row.get();
    return row;
  }
  case Weather:
    return visible("weather") && m_services.weather
        ? summary("weather", m_view.weatherGlyph, m_view.temperature, m_view.conditions)
        : nullptr;
  case Calendar:
    return visible("calendar") ? calendarCard() : nullptr;
  case Media:
    return visible("media") ? media() : nullptr;
  case Profile:
    return profileCard();
  case Volume:
    return visible(pollen::desktop::ipc::audio::tab) ? levelRow(Speaker) : nullptr;
  case Microphone:
    return visible(pollen::desktop::ipc::audio::tab) ? levelRow(LevelId::Microphone) : nullptr;
  case Brightness:
    return visible("monitor") ? levelRow(LevelId::Brightness) : nullptr;
  case Spacer:
    return ui::spacer();
  case System:
    return visible("system") ? systemSummary() : nullptr;
  }
  std::unreachable();
}

std::unique_ptr<Flex> HomeTab::calendarCard() {
  Glyph* calendar = nullptr;
  Glyph* chevron = nullptr;
  auto agenda = ui::row(
      {.align = FlexAlign::Center,
       .gap = scaled(Style::spaceMd),
       .paddingV = scaled(Style::spaceSm),
       .paddingH = scaled(kCardInset),
       .minHeight = scaled(Style::controlHeightLg)},
      ui::glyph(
          {.out = &calendar,
           .glyph = "calendar-event",
           .glyphSize = scaled(control_center::kRowGlyphSize),
           .color = colorSpecFromRole(ColorRole::Primary)}
      ),
      line(&m_view.event, scaled(Style::fontSizeTitle), FontWeight::SemiBold),
      ui::label(
          {.out = &m_view.eventTime,
           .font = {.size = scaled(Style::fontSizeCaption)},
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
      ),
      ui::glyph({.out = &chevron, .glyph = "chevron-right", .glyphSize = scaled(Style::baseGlyphSize)})
  );
  link(
      *agenda, "calendar",
      {{calendar, ColorRole::Primary}, {m_view.event}, {m_view.eventTime, ColorRole::OnSurfaceVariant}, {chevron}}
  );
  return agenda;
}

std::unique_ptr<Flex> HomeTab::systemSummary() {
  Glyph* activity = nullptr;
  Glyph* chevron = nullptr;
  std::vector<ItemPart> systemParts;
  systemParts.reserve(10);
  const float metricSize = scaled(Style::fontSizeCaption);
  auto metric = [&](std::string name, Label*& value) {
    Label* caption = nullptr;
    auto row = ui::row(
        {.align = FlexAlign::Center, .gap = scaled(control_center::kCompactTextGap)},
        ui::label(
            {.out = &caption,
             .text = std::move(name),
             .font = {.size = metricSize},
             .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
             .maxLines = 1}
        ),
        ui::label({.out = &value, .font = {.size = metricSize, .weight = FontWeight::SemiBold}, .maxLines = 1})
    );
    systemParts.push_back({caption, ColorRole::OnSurfaceVariant});
    systemParts.push_back({value});
    return row;
  };
  // Only the readings wrap. Keep both icons centered in the full hit area.
  auto summary = ui::row(
      {.align = FlexAlign::Center,
       .gap = scaled(Style::spaceXs),
       // Centers the icon under those of the level bars.
       .paddingH = scaled(Style::spaceSm),
       .minHeight = scaled(Style::controlHeightSm)},
      ui::glyph(
          {.out = &activity,
           .glyph = "activity-heartbeat",
           .glyphSize = scaled(control_center::kRowGlyphSize),
           .color = colorSpecFromRole(ColorRole::Primary)}
      ),
      ui::row(
          {.align = FlexAlign::Center,
           .justify = FlexJustify::SpaceBetween,
           .wrap = true,
           .gap = scaled(Style::spaceXs),
           .flexGrow = 1.0F},
          metric("CPU", m_view.usage[0]), metric("RAM", m_view.usage[1]), metric("GPU", m_view.usage[2]),
          metric(i18n::tr("control-center.home.uptime"), m_view.uptime)
      ),
      ui::glyph({.out = &chevron, .glyph = "chevron-right", .glyphSize = scaled(Style::baseGlyphSize)})
  );
  systemParts.push_back({activity, ColorRole::Primary});
  systemParts.push_back({chevron});
  link(*summary, "system", std::move(systemParts));
  return summary;
}

void HomeTab::syncUptime() {
  if (!m_view.uptime) {
    return;
  }
  if (const auto uptime = systemUptime()) {
    // The metrics row is too narrow for three units.
    m_view.uptime->setText(formatCompactDuration(*uptime, 2));
  } else {
    m_view.uptime->setText("—");
  }
}

void HomeTab::syncGlance() {
  if (m_view.batteryRow) {
    const auto& upower = *m_services.upower;
    const auto& state = upower.state();
    const auto& path = upower.statePeripheralPath();
    const auto* device = path.empty() ? nullptr : upower.deviceForSelector(path);
    const bool present = state.isPresent && (path.empty() || device);
    m_view.batteryRow->setVisible(present);
    if (present) {
      m_view.batteryGlyph->setGlyph(
          device ? batteryDeviceGlyphName(device->type)
                 : batteryGlyphName(state.percentage, state.state, state.powerSupply)
      );
      m_view.batteryPercent->setText(percent(state.percentage));
      m_view.batteryDetail->setText(
          device ? control_center::deviceDisplayName(*device) : batteryStateLabel(state.state)
      );
    }
  }

  if (m_view.weatherGlyph) {
    const auto& weather = *m_services.weather;
    const auto& now = weather.snapshot().current;
    const bool ready = weather.locationConfigured() && weather.hasData();
    m_view.weatherGlyph->setGlyph(
        ready ? WeatherService::glyphForCode(now.weatherCode, now.isDay) : "weather-cloud-sun"
    );
    m_view.temperature->setText(
        ready ? weather.temperatureLabel(now.temperatureC) : i18n::tr("control-center.tabs.weather")
    );
    m_view.conditions->setText(
        ready                               ? WeatherService::descriptionForCode(now.weatherCode)
            : !weather.locationConfigured() ? i18n::tr("control-center.weather.no-location-title")
            : weather.loading()             ? i18n::tr("control-center.weather.fetching")
                                            : i18n::tr("control-center.weather.data-unavailable")
    );
  }

  const auto* config = m_services.config ? &m_services.config->config() : nullptr;
  const auto* timeFormat = config ? config->shell.timeFormat.c_str() : "%H:%M";
  if (m_view.time) {
    m_view.time->setText(formatLocalTime(timeFormat));
    m_view.date->setText(formatLocalTime(config ? config->shell.dateFormat.c_str() : "%A, %d %B"));
  }
  if (m_view.event) {
    syncCalendar(timeFormat);
  }
  if (m_view.uptime) {
    const auto stats = m_services.sysmon ? m_services.sysmon->latest() : SystemStats{};
    m_view.usage[0]->setText(stats.sampledAt.time_since_epoch().count() ? percent(stats.cpuUsagePercent) : "—");
    m_view.usage[1]->setText(stats.ramTotalMb ? percent(stats.ramUsagePercent) : "—");
    m_view.usage[2]->setText(stats.gpuUsagePercent ? percent(*stats.gpuUsagePercent) : "—");
  }
}

void HomeTab::syncCalendar(const char* timeFormat) {
  const CalendarEvent* next = nullptr;
  if (m_services.calendar) {
    const auto now = std::chrono::system_clock::now();
    for (const auto& event : m_services.calendar->snapshot().events) {
      if (!event.declined && event.end > now && (!next || event.start < next->start)) {
        next = &event;
      }
    }
  }
  if (next && !next->title.empty()) {
    m_view.event->setText(next->title);
  } else if (const auto title = m_tabTitle("calendar"); !title.empty()) {
    m_view.event->setText(i18n::tr(title));
  }
  m_view.eventTime->setVisible(next != nullptr);
  std::string when;
  if (next) {
    const auto start = std::chrono::system_clock::to_time_t(next->start);
    if (formatLocalUnixTime(start, "%F") != formatLocalTime("%F")) {
      when = formatLocalUnixTime(start, "%a %d ");
    }
    when += next->allDay ? i18n::tr("control-center.calendar.all-day") : formatLocalUnixTime(start, timeFormat);
  }
  m_view.eventTime->setText(when);
}

const BrightnessDisplay* HomeTab::currentDisplay() const {
  return m_services.brightness ? m_services.brightness->findByOutput(PanelManager::instance().attachedPanelOutput())
                               : nullptr;
}

std::unique_ptr<Flex> HomeTab::levelRow(LevelId id) {
  auto& level = m_view.levels[id];
  const auto scale = contentScale();
  const std::string_view tab = id == Brightness ? "monitor" : pollen::desktop::ipc::audio::tab;
  const auto openDetails = [tab] { openView(tab); };
  // The bar draws the icon. This transparent target over it takes the click.
  auto colors = Button::defaultPalette(ButtonVariant::Ghost);
  colors.hover.bg = interactionOverlay(colorSpecFromRole(ColorRole::OnSurface), Interaction::Hover);
  colors.pressed.bg = interactionOverlay(colorSpecFromRole(ColorRole::OnSurface), Interaction::Press);
  auto icon = ui::button(
      {.out = &level.icon,
       .customPalette = colors,
       .padding = 0,
       .styleRadius = Style::radiusMd,
       .styleRadiusScale = scale,
       .width = scaled(Style::controlHeightSm),
       .height = scaled(Style::controlHeightSm)}
  );
  if (id == Brightness) {
    icon->setOnClick(openDetails);
    icon->setTooltip(i18n::tr(m_tabTitle(tab)));
  } else {
    icon->setOnClick([this, id] {
      if (auto* audio = m_services.audio) {
        const auto* node = id == Microphone ? audio->defaultSource() : audio->defaultSink();
        if (node && node->available) {
          if (id == Microphone) {
            audio->setMicMuted(!node->muted);
          } else {
            audio->setMuted(!node->muted);
          }
        }
      }
    });
  }
  auto slider = control_center::levelSlider(scale, &level.slider, 1.0, [this, id](double value) {
    if (m_syncingLevels) {
      return;
    }
    m_view.levels[id].slider->setText(percent(value * 100.0));
    if (id == Brightness) {
      if (const auto* display = currentDisplay()) {
        m_adjustment.queue(*display, static_cast<float>(value));
      }
    } else if (auto* audio = m_services.audio) {
      if (id == Microphone) {
        audio->setMicVolume(static_cast<float>(value));
      } else {
        audio->setVolume(static_cast<float>(value));
      }
    }
  });
  const float height = scaled(34.0F);
  slider->setControlHeight(height);
  slider->setFilled(scale);
  if (id == Brightness) {
    slider->setOnDragEnd([this] { m_adjustment.flush(); });
  }
  // Inside the slider's own hit area, scrolling over the icon still adjusts the level.
  slider->inputArea()->addChild(std::move(icon));
  return ui::row(
      {.align = FlexAlign::Center}, std::move(slider),
      ui::splitDetails(
          {.out = &level.details,
           .divider = &level.divider,
           .scale = scale,
           .height = height,
           .tooltip = i18n::tr(m_tabTitle(tab)),
           .onClick = openDetails}
      )
  );
}

bool HomeTab::dragging() const {
  return std::ranges::any_of(m_view.levels, [](const Level& level) {
    return level.slider && level.slider->dragging();
  });
}

void HomeTab::syncLevels() {
  const auto sync = [this](const Level& level, bool available, double value, double minimum, double maximum) {
    level.slider->setEnabled(available);
    level.slider->setSurfaceOpacity(panelCardOpacity());
    level.details->setSurfaceOpacity(panelCardOpacity());
    if (!level.slider->dragging()) {
      m_syncingLevels = true;
      level.slider->setRange(minimum, maximum);
      level.slider->setValue(value);
      m_syncingLevels = false;
      level.slider->setText(available ? percent(value * 100.0) : "—");
    }
  };

  const auto* config = m_services.config ? &m_services.config->config() : nullptr;
  if (const auto& level = m_view.levels[Brightness]; level.slider) {
    const auto* display = currentDisplay();
    const bool available = display && display->controllable;
    const float minimum = config ? config->brightness.minimumBrightness : 0.0F;
    const float value = available ? std::max(m_adjustment.value(*display), minimum) : 0.0F;
    level.slider->setGlyph(available && value < 0.4F ? "brightness-low" : "brightness-high");
    sync(level, available, value, minimum, 1.0);
  }

  const float maximum = config ? maxAudioVolume(config->audio) : 1.0F;
  for (const auto id : {Speaker, Microphone}) {
    const auto& level = m_view.levels[id];
    if (!level.slider) {
      continue;
    }
    const auto* audio = m_services.audio;
    const auto* node = audio ? (id == Speaker ? audio->defaultSink() : audio->defaultSource()) : nullptr;
    const bool available = node && node->available;
    const bool muted = available && node->muted;
    level.slider->setGlyph(
        id == Speaker ? (muted ? "volume-off" : "volume") : (muted ? "microphone-off" : "microphone")
    );
    level.icon->setEnabled(available);
    level.slider->setFillActive(!muted);
    sync(level, available, available ? node->volume : 0.0, 0.0, maximum);
  }
}

std::unique_ptr<Flex> HomeTab::media() {
  const auto scale = contentScale();
  auto card = ui::row(
      {.out = &m_view.mediaCard,
       .align = FlexAlign::Center,
       .gap = scaled(Style::spaceMd),
       .paddingH = scaled(kCardInset),
       .height = scaled(kArtworkSize + 2 * kCardInset)}
  );
  card->addChild(picture(m_view.art, "music", kArtworkSize, Style::radiusLg));
  auto info = ui::column(
      {.out = &m_view.track, .align = FlexAlign::Stretch, .gap = scaled(Style::spaceXs), .flexGrow = 1.0F},
      ui::label(
          {.out = &m_view.title,
           .font = {.size = scaled(Style::fontSizeBody), .weight = FontWeight::SemiBold},
           .maxLines = 1,
           .baselineMode = LabelBaselineMode::TextFixedHeight}
      ),
      ui::label(
          {.out = &m_view.artist,
           .font = {.size = scaled(Style::fontSizeCaption)},
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
           .maxLines = 1}
      )
  );
  card->addChild(std::move(info));
  const std::vector<ItemPart> parts{{m_view.title}, {m_view.artist, ColorRole::OnSurfaceVariant}};
  const auto restFill = colorSpecFromRole(ColorRole::SurfaceContainerHigh, panelCardOpacity());
  auto* target = link(*card, "media", parts, restFill);
  if (!target) {
    return card;
  }
  auto controls = ui::row(
      {.align = FlexAlign::Center, .gap = scaled(Style::spaceSm), .opacity = 0.0F, .participatesInLayout = false}
  );
  controls->setHitTestVisible(false);
  controls->addChild(iconButton(
      scale, "media-prev",
      [this] {
        if (m_services.mpris) {
          m_services.mpris->previousActive();
        }
      },
      &m_view.previous
  ));
  controls->addChild(iconButton(
      scale, "media-play",
      [this] {
        if (m_services.mpris) {
          m_services.mpris->playPauseActive();
        }
      },
      &m_view.play
  ));
  controls->addChild(iconButton(
      scale, "media-next",
      [this] {
        if (m_services.mpris) {
          m_services.mpris->nextActive();
        }
      },
      &m_view.next
  ));
  // Entering a button leaves the card's hit area. Keep the card painted as hovered so its fill does not flicker.
  const auto paintCard = [surface = card.get(), target, parts, restFill, scale](bool hovered) {
    applyItemState(
        *surface, {.target = target->focused() && InputDispatcher::keyboardModality(), .hovered = hovered}, parts,
        {.restFill = restFill, .scale = scale}
    );
    PanelManager::instance().requestRedraw();
  };
  auto colors = Button::defaultPalette(ButtonVariant::Ghost);
  colors.hover = colors.normal;
  colors.hover.label = colors.pressed.label = colorSpecFromRole(ColorRole::Primary);
  for (auto* button : {m_view.previous, m_view.play, m_view.next}) {
    button->setCustomPalette(colors);
    button->setOnEnter([paintCard] { paintCard(true); });
    button->setOnLeave([paintCard] { paintCard(false); });
  }
  // Gaps in the controls must hit the same card target that revealed them.
  m_view.playback = {
      .content = m_view.artist, .controls = target->addChild(std::move(controls)), .move = [this](float progress) {
        placePlayback(progress);
      }
  };
  return card;
}

// The controls rise into the artist's line and push the title up. Both states stay centered in the card.
void HomeTab::placePlayback(float progress) {
  const float height = m_view.mediaCard->height();
  const float gap = scaled(Style::spaceXs);
  const float buttonHeight = scaled(Style::controlHeightSm);
  const float restY = (height - m_view.track->height()) * 0.5F;
  const float raisedY = (height - m_view.title->height() - gap - buttonHeight) * 0.5F;
  const float y = std::lerp(restY, raisedY, progress);
  m_view.track->setPosition(m_view.track->x(), y);
  // Align the first glyph, rather than its button's padding, with the title.
  const float inset = scaled((Style::controlHeightSm - control_center::kActionGlyphSize) * 0.5F);
  m_view.playback.controls->setPosition(m_view.track->x() - inset, y + m_view.title->height() + gap);
}

void HomeTab::syncMedia(Renderer& renderer) {
  const auto player = m_services.mpris ? m_services.mpris->activePlayer() : std::nullopt;
  const bool playing = player && player->playbackStatus == "Playing";
  m_view.playback.controls->setVisible(player.has_value());
  m_view.previous->setEnabled(player && player->canControl && player->canGoPrevious);
  m_view.next->setEnabled(player && player->canControl && player->canGoNext);
  m_view.play->setEnabled(player && player->canControl && (playing ? player->canPause : player->canPlay));
  m_view.play->setGlyph(playing ? "media-pause" : "media-play");
  m_view.title->setText(
      player ? (player->title.empty() ? player->identity : player->title)
             : i18n::tr("control-center.media.nothing-playing")
  );
  m_view.artist->setText(player ? mpris::joinArtists(player->artists) : "");
  m_view.artist->setVisible(player && !player->artists.empty());
  const auto path = player ? mpris::resolveArtworkSource(
                                 m_services.httpClient, m_downloads, mpris::effectiveArtUrl(*player),
                                 [] { PanelManager::instance().refreshPanel("control-center"); }, m_lifetime
                             )
                           : "";
  m_view.art.load(renderer, path);
}

std::unique_ptr<Flex> HomeTab::profileCard() {
  const auto scale = contentScale();
  auto avatar = picture(m_view.avatar, "user", kAvatarSize, kAvatarSize / 2);
  // The avatar stays circular whatever the interface rounding.
  avatar->setRadius(scaled(kAvatarSize) / 2);
  m_view.avatar.image->setRadius(scaled(kAvatarSize) / 2);
  auto colors = Button::defaultPalette(ButtonVariant::Ghost);
  colors.normal.label = clearColorSpec();
  colors.hover.bg = colors.pressed.bg = fixedColorSpec({0, 0, 0, 0.5F});
  colors.hover.label = colors.pressed.label = fixedColorSpec({1, 1, 1, 1});
  auto edit = ui::button(
      {.out = &m_view.avatarEdit,
       .glyph = "pencil",
       .glyphSize = scaled(control_center::kActionGlyphSize),
       .customPalette = colors,
       .tooltip = i18n::tr("control-center.home.account-settings"),
       .padding = 0,
       .width = scaled(kAvatarSize),
       .height = scaled(kAvatarSize),
       .onClick = [] { PanelManager::instance().openSettingsWindow("profile"); }}
  );
  edit->setRadius(scaled(kAvatarSize) / 2);
  edit->setParticipatesInLayout(false);
  avatar->addChild(std::move(edit));
  auto profile = ui::row(
      {.align = FlexAlign::Center, .gap = scaled(Style::spaceMd)}, std::move(avatar),
      ui::column(
          {.align = FlexAlign::Stretch,
           .justify = FlexJustify::Center,
           .minHeight = scaled(kAvatarSize),
           .flexGrow = 1.0F},
          ui::label(
              {.text = sessionDisplayName(),
               .font = {.size = scaled(Style::fontSizeTitle), .weight = FontWeight::Bold},
               .maxLines = 1}
          ),
          ui::label(
              {.text = hostName(),
               .font = {.size = scaled(Style::fontSizeCaption)},
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 1}
          )
      ),
      iconButton(scale, "settings", [] { PanelManager::instance().openSettingsWindow(); })
  );
  if (m_services.config && m_services.config->config().controlCenter.showAvatarBorder) {
    m_view.avatar.image->setBorder(colorSpecFromRole(ColorRole::OnSurface, 0.14F), scaled(Style::borderWidth));
  }
  if (!m_services.config || m_services.config->config().controlCenter.showSessionButton) {
    if (m_services.session) {
      profile->addChild(iconButton(scale, "lock", [this] { (void)m_services.session->lock(); }));
    }
    profile->addChild(iconButton(scale, "power", [] { PanelManager::instance().togglePanel("session"); }));
  }
  return profile;
}

bool HomeTab::compact() const {
  if (m_view.root) {
    return !m_view.left || !m_view.right;
  }
  if (!m_services.config) {
    return false;
  }
  const auto& config = m_services.config->config().controlCenter;
  return config.homeLeft.empty() || config.homeRight.empty();
}

std::unique_ptr<Flex> HomeTab::create() {
  auto row = ui::row(
      {.out = &m_view.root,
       .align = FlexAlign::Stretch,
       // Match the panel's side gutter, so each column is centered between the edge and the divider.
       .gap = scaled(Style::panelPadding + control_center::kViewInset),
       .paddingV = scaled(kColumnInset)}
  );
  const auto addStack = [&](ScrollView*& scroll) {
    row->addChild(
        ui::scrollView(
            {.out = &scroll,
             .contentScale = contentScale(),
             // Tiles have fractional widths. Keep their snapped edges inside the clip.
             .viewportPaddingH = scaled(Style::borderWidth),
             .viewportPaddingV = 0,
             .flexGrow = 1.0F}
        )
    );
    scroll->content()->setAlign(FlexAlign::Stretch);
    scroll->content()->setGap(scaled(Style::spaceSm));
    return scroll->content();
  };
  static const ControlCenterConfig defaults;
  const auto& config = m_services.config ? m_services.config->config().controlCenter : defaults;
  auto* left = config.homeLeft.empty() ? nullptr : addStack(m_view.left);
  if (left && !config.homeRight.empty()) {
    m_view.divider = row->addChild(ui::separator({}));
  }
  auto* right = config.homeRight.empty() ? nullptr : addStack(m_view.right);
  m_controls.build(left, right, config, m_services, m_tabTitle, contentScale(), [this](control_center::HomeCard card) {
    return createCard(card);
  });
  row->addChild(
      ui::column(
          {.out = &m_view.empty,
           .align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .flexGrow = 1.0F,
           .visible = false},
          ui::button({.text = i18n::tr("control-center.home.customize"), .glyph = "settings", .onClick = [] {
                        PanelManager::instance().openSettingsWindow("control-center");
                      }})
      )
  );
  return row;
}

void HomeTab::doLayout(Renderer& renderer, float width, float height) {
  auto& view = m_view;
  m_controls.reconcileCards(renderer, contentScale());
  bool empty = true;
  for (auto* stack : {view.left, view.right}) {
    if (stack) {
      stack->content()->setMinHeight(std::max(0.0F, height - 2 * scaled(kColumnInset)));
      empty = empty && std::ranges::none_of(stack->content()->children(), [](const auto& child) {
                return child->visible() && !dynamic_cast<Spacer*>(child.get());
              });
    }
  }
  view.empty->setVisible(empty);
  for (Node* node : {static_cast<Node*>(view.left), static_cast<Node*>(view.right), view.divider}) {
    if (node) {
      node->setVisible(!empty);
    }
  }
  view.root->setSize(width, height);
  view.root->layout(renderer);
  for (auto [row, area] : view.links) {
    area->setFrameSize(row->width(), row->height());
  }
  if (view.mediaCard && view.mediaCard->visible()) {
    auto& playback = view.playback;
    playback.controls->setSize(view.track->width(), scaled(Style::controlHeightSm));
    playback.controls->layout(renderer);
    // Layout can run mid-reveal and resets the track to its resting position.
    placePlayback(playback.controls->opacity());
  }
  for (const auto& level : view.levels) {
    if (level.slider) {
      ui::joinSplit(renderer, *level.slider, *level.details, *level.divider, level.slider->parent()->width());
      level.icon->layout(renderer);
      const float inset = (level.slider->height() - level.icon->height()) * 0.5F;
      level.icon->setPosition(Style::rtl() ? level.slider->width() - inset - level.icon->width() : inset, inset);
    }
  }
  if (view.avatarEdit) {
    view.avatarEdit->layout(renderer);
  }
  if (view.preview) {
    layoutClock(renderer);
  }
}

void HomeTab::layoutClock(Renderer& renderer) {
  auto& view = m_view;
  const float w = view.preview->width();
  const float h = view.preview->height();
  view.wallpaper->setSize(w, h);
  view.wallpaper->layout(renderer);

  view.date->setMaxWidth(std::max(1.0F, w - scaled(2 * Style::spaceMd)));
  view.date->measure(renderer);
  const float gap = view.date->text().empty() ? 0 : view.date->height() + scaled(Style::spaceXs);
  const float size = scaled(Style::fontSizeHeader * 4);
  const auto metrics = renderer.measureText(view.time->text(), view.time->font().sized(size));
  const float ink = metrics.inkBottom - metrics.inkTop;
  const float scale =
      std::min({1.0F, w * 0.6F / std::max(1.0F, metrics.width), std::max(1.0F, h * 0.8F - gap) / std::max(1.0F, ink)});
  view.time->setFontSize(size * scale);
  view.time->measure(renderer);
  const float top = (h - gap - ink * scale) * 0.5F;
  view.date->setPosition((w - view.date->width()) * 0.5F, top);
  view.time->setPosition((w - view.time->width()) * 0.5F, (h + gap - view.time->height()) * 0.5F);
}

void HomeTab::Overlay::reveal(bool show) {
  if (show == revealed) {
    return;
  }
  revealed = show;
  const float target = show ? 1.0F : 0.0F;
  auto* animations = controls->animationManager();
  if (animations && revealAnimId && animations->retargetSpring(revealAnimId, target)) {
    return;
  }
  const auto fade = [label = content, actions = controls, move = move](float value) {
    label->setOpacity(1.0F - value);
    actions->setOpacity(value);
    move(value);
  };
  if (animations) {
    if (revealAnimId) {
      animations->cancel(revealAnimId);
    }
    revealAnimId = animations->animateSpring({controls->opacity()}, target, kControlSpring, fade, {}, content);
  } else {
    revealAnimId = 0;
    fade(target);
  }
}

void HomeTab::onFrameTick(float, Renderer& renderer) {
  const auto& input = PanelManager::instance().inputDispatcher();
  const auto active = [&](const Node* target) {
    return isNodeInSubtree(input.hoveredArea(), target)
        || (InputDispatcher::keyboardModality() && isNodeInSubtree(input.focusedArea(), target));
  };
  if (m_view.wallpaperLink) {
    m_view.wallpaperBadge->setOpacity(active(m_view.wallpaperLink) ? 1.0F : 0.0F);
  }
  auto& playback = m_view.playback;
  if (playback.controls) {
    const bool show = playback.controls->visible() && active(m_view.mediaCard);
    playback.controls->setHitTestVisible(show);
    playback.reveal(show);
    if (auto& title = *m_view.title; title.autoScroll() != show) {
      title.setAutoScroll(show);
      // The label keeps its size, so only its text is measured again.
      LayoutConstraints constraints;
      constraints.setExactWidth(title.width());
      static_cast<Node&>(title).measure(renderer, constraints);
    }
  }
}

void HomeTab::doUpdate(Renderer& renderer) {
  if (!m_active || !m_view.root) {
    return;
  }
  syncGlance();
  m_controls.sync(panelCardOpacity());
  syncLevels();
  if (m_view.playback.controls) {
    syncMedia(renderer);
  }
  if (m_view.avatar.image) {
    const auto avatar =
        m_services.config ? shell::resolvedAvatarPath(m_services.accounts, m_services.config->config()) : "";
    m_view.avatar.load(renderer, avatar);
  }
  if (m_view.preview) {
    syncWallpaper(renderer);
  }
}

void HomeTab::syncWallpaper(Renderer& renderer) {
  const auto preview = m_services.wallpaper
      ? m_services.wallpaper->preview(PanelManager::instance().attachedPanelOutput())
      : Wallpaper::Preview{};
  const bool empty = !preview.texture.valid() && preview.background.a == 0.0F;
  m_view.wallpaper->setExternalTexture(renderer, preview.texture);
  if (empty) {
    m_view.preview->clearFill();
  } else {
    m_view.preview->setFill(
        preview.background.a > 0.0F ? fixedColorSpec(preview.background) : colorSpecFromRole(ColorRole::Surface)
    );
  }
  const auto foreground = empty ? colorSpecFromRole(ColorRole::OnSurface)
      : preview.texture.valid() ? fixedColorSpec({1, 1, 1, 1})
                                : fixedColorSpec(readableTextColorForBackground(preview.background));
  m_view.time->setColor(foreground);
  m_view.date->setColor(foreground);
  m_view.wallpaperIcon->setGlyph(empty ? "photo-off" : "photo");
}

void HomeTab::setActive(bool active) {
  if (m_active == active) {
    return;
  }
  m_active = active;
  m_controls.setActive(active);
  if (active) {
    if (m_view.preview && m_services.wallpaper) {
      m_wallpaperChanged =
          m_services.wallpaper->changed().connect([] { PanelManager::instance().refreshPanel("control-center"); });
    }
    if (m_view.uptime && m_services.sysmon) {
      m_services.sysmon->retainGpuUsage();
    }
    if (m_services.brightness && m_view.levels[Brightness].slider) {
      m_services.brightness->requestDdcRefresh();
    }
    if (m_view.time || m_view.event || m_view.uptime) {
      syncUptime();
      m_clockTimer.startRepeating(std::chrono::seconds(1), [this] {
        syncUptime();
        PanelManager::instance().refreshPanel("control-center");
      });
    }
  } else {
    m_wallpaperChanged.disconnect();
    m_adjustment.flush();
    m_clockTimer.stop();
    if (m_view.uptime && m_services.sysmon) {
      m_services.sysmon->releaseGpuUsage();
    }
  }
}

void HomeTab::onClose() {
  setActive(false);
  m_view = {};
  m_controls.onClose();
}
