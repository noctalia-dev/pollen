#include "shell/control_center/tabs/home_tab.h"

#include "calendar/calendar_service.h"
#include "config/config_service.h"
#include "dbus/mpris/mpris_art.h"
#include "dbus/mpris/mpris_service.h"
#include "i18n/i18n.h"
#include "notification/notification_display_name.h"
#include "notification/notification_manager.h"
#include "pipewire/pipewire_service.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "shell/panel/panel_manager.h"
#include "shell/profile/avatar_path.h"
#include "shell/session/session_action_runner.h"
#include "shell/wallpaper/wallpaper.h"
#include "system/distro_info.h"
#include "system/system_monitor_service.h"
#include "time/time_format.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/split_pane_focus.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>

namespace {
  constexpr std::size_t kTilesPerPage = 5;
  constexpr float kAvatarSize = Style::controlHeightLg;
  constexpr float kColumnInset = Style::panelPadding * 0.5F;
  constexpr float kArtworkSize = Style::controlHeightLg + Style::spaceLg;
  constexpr float kPreviewHeight = Style::controlHeightLg * 3 - Style::spaceSm;

  void openView(std::string_view tab) { PanelManager::instance().showPanel("control-center", {.context = tab}); }

  using control_center::iconButton;

  // The content underneath supplies the feedback. Keep the hit target transparent even on press.
  void configureOverlayButton(Button& button) {
    auto colors = Button::defaultPalette(ButtonVariant::Ghost);
    colors.hover = colors.normal;
    colors.pressed = colors.normal;
    button.setCustomPalette(colors);
    button.setOnEnter([] { PanelManager::instance().requestRedraw(); });
    button.setOnLeave([] { PanelManager::instance().requestRedraw(); });
  }

  std::unique_ptr<Label>
  line(Label** out, float size, FontWeight weight = FontWeight::Normal, ColorRole color = ColorRole::OnSurface) {
    return ui::label(
        {.out = out,
         .fontSize = size,
         .fontWeight = weight,
         .color = colorSpecFromRole(color),
         .maxLines = 1,
         .flexGrow = 1.0F}
    );
  }

  std::string percent(double value) { return std::format("{:.0f}%", value); }

  // A small box blur reuses the live labels' cached glyphs under the controls.
  std::unique_ptr<Node> blurredTrack(const Node& track, float offset) {
    auto blur = ui::node({.visible = false, .participatesInLayout = false, .hitTestVisible = false});
    const std::array offsets{-offset, 0.0F, offset};
    for (float x : offsets) {
      for (float y : offsets) {
        auto sample = std::make_unique<RenderProxyNode>(&track);
        sample->setPosition(x, y);
        sample->setOpacity(0.3F / (offsets.size() * offsets.size()));
        blur->addChild(std::move(sample));
      }
    }
    return blur;
  }
} // namespace

bool HomeTab::narrow() const {
  return m_services.config && m_services.config->config().controlCenter.width < ControlCenterConfig::kDefaultWidth;
}

bool HomeTab::visible(std::string_view tab) const {
  if (!m_services.config) {
    return true;
  }
  const auto& config = m_services.config->config();
  return (tab != "system" || config.system.monitor.enabled)
      && !std::ranges::contains(config.controlCenter.hiddenTabs, tab);
}

// Put one focusable hit target over the whole summary, including its chevron.
InputArea* HomeTab::link(Flex& row, std::string_view tab, std::vector<ItemPart> parts, ColorSpec restFill) {
  if (!visible(tab)) {
    return nullptr;
  }
  row.setStyleRadius(Style::radiusLg, contentScale());
  auto& area = addActionOverlay(
      row, [tab] { openView(tab); },
      {.style = {.restFill = restFill, .scale = contentScale()}, .parts = std::move(parts), .requestRedraw = [] {
         PanelManager::instance().requestRedraw();
       }}
  );
  area.setZIndex(3);
  m_view.links.emplace_back(&row, &area);
  return &area;
}

std::unique_ptr<Flex> HomeTab::picture(Picture& slot, const char* fallback, float size, float radius) {
  auto frame = ui::column(
      {.align = FlexAlign::Center,
       .justify = FlexJustify::Center,
       .fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh),
       .radius = scaled(radius),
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
           .radius = scaled(radius),
           .width = scaled(size),
           .height = scaled(size),
           .participatesInLayout = false}
      )
  );
  return frame;
}

void HomeTab::Picture::load(Renderer& renderer, const std::string& path) {
  if (source != path) {
    source = path;
    image->clear(renderer);
    if (!source.empty()) {
      image->setSourceFile(
          renderer, source, {.targetSize = static_cast<int>(image->width()), .centerSquareCrop = true}
      );
    }
  }
  fallback->setVisible(!image->hasImage());
}

std::unique_ptr<Flex> HomeTab::glance() {
  const bool showSystem = visible("system");
  const bool alignWithMedia = showSystem && visible("media");
  auto column = ui::column({.align = FlexAlign::Stretch, .justify = FlexJustify::SpaceBetween, .flexGrow = 1.07F});
  column->setPadding(scaled(kColumnInset), 0, alignWithMedia ? 0 : scaled(kColumnInset), 0);
  auto frame =
      ui::column({.align = FlexAlign::Stretch, .padding = scaled(Style::spaceXs), .height = scaled(kPreviewHeight)});
  auto preview = ui::column(
      {.out = &m_view.preview,
       .align = FlexAlign::End,
       .justify = FlexJustify::End,
       .padding = scaled(Style::spaceMd),
       .fill = colorSpecFromRole(ColorRole::Surface),
       .styleRadius = Style::radiusMd,
       .styleRadiusScale = contentScale(),
       .flexGrow = 1.0F}
  );
  preview->addChild(
      ui::image(
          {.out = &m_view.wallpaper,
           .fit = ImageFit::Cover,
           .styleRadius = Style::radiusMd,
           .styleRadiusScale = contentScale(),
           .participatesInLayout = false}
      )
  );
  preview->addChild(
      ui::row(
          {.out = &m_view.wallpaperBadge,
           .align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .fill = fixedColorSpec({0, 0, 0, 0.5F}),
           .radius = scaled(Style::controlHeightSm) * 0.5F,
           .width = scaled(Style::controlHeightSm),
           .height = scaled(Style::controlHeightSm)},
          ui::glyph(
              {.glyph = "photo",
               .glyphSize = scaled(control_center::kActionGlyphSize),
               .color = fixedColorSpec({1, 1, 1, 1})}
          )
      )
  );
  preview->addChild(
      ui::glyph({
          .out = &m_view.emptyWallpaper,
          .glyph = "photo-off",
          .glyphSize = scaled(Style::controlHeightSm),
          .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
      })
  );
  frame->addChild(std::move(preview));
  link(
      *frame, "wallpaper", {{m_view.emptyWallpaper, ColorRole::OnSurfaceVariant}}, colorSpecFromRole(ColorRole::Surface)
  );
  column->addChild(std::move(frame));

  const bool showCalendar = visible("calendar");
  Glyph* calendar = nullptr;
  Glyph* chevron = nullptr;
  auto agenda = ui::row(
      {.align = FlexAlign::Center,
       .gap = scaled(Style::spaceMd),
       .paddingH = scaled(Style::spaceXs),
       .minHeight = scaled(Style::controlHeightLg)},
      ui::glyph(
          {.out = &calendar,
           .glyph = "calendar-event",
           .glyphSize = scaled(control_center::kRowGlyphSize),
           .color = colorSpecFromRole(ColorRole::Primary)}
      ),
      ui::column(
          {.align = FlexAlign::Stretch, .gap = scaled(Style::spaceXs), .flexGrow = 1.0F},
          ui::row(
              {.align = FlexAlign::Center, .gap = scaled(Style::spaceMd)},
              ui::label(
                  {.out = &m_view.time,
                   .fontSize = scaled(Style::fontSizeTitle),
                   .fontWeight = FontWeight::SemiBold,
                   .maxLines = 1}
              ),
              line(&m_view.date, scaled(Style::fontSizeBody), FontWeight::Normal, ColorRole::OnSurfaceVariant)
          ),
          ui::row(
              {.out = &m_view.eventRow, .align = FlexAlign::Center, .gap = scaled(Style::spaceSm)},
              line(&m_view.event, scaled(Style::fontSizeBody)),
              ui::label(
                  {.out = &m_view.eventTime,
                   .fontSize = scaled(Style::fontSizeCaption),
                   .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
              )
          )
      ),
      ui::glyph(
          {.out = &chevron,
           .glyph = "chevron-right",
           .glyphSize = scaled(Style::baseGlyphSize),
           .visible = showCalendar}
      )
  );
  link(
      *agenda, "calendar",
      {{calendar, ColorRole::Primary},
       {m_view.time},
       {m_view.date, ColorRole::OnSurfaceVariant},
       {m_view.event},
       {m_view.eventTime, ColorRole::OnSurfaceVariant},
       {chevron}}
  );
  column->addChild(std::move(agenda));

  auto bell = ui::glyph(
      {.glyph = "bell",
       .glyphSize = scaled(control_center::kRowGlyphSize),
       .color = colorSpecFromRole(ColorRole::Primary)}
  );
  const float badgeSize = scaled(control_center::kBadgeFontSize + 2 * Style::spaceXs);
  bell->addChild(
      ui::row(
          {.out = &m_view.unreadBadge,
           .align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .paddingH = scaled(Style::spaceXs),
           .fill = colorSpecFromRole(ColorRole::Primary),
           .radius = badgeSize * 0.5F,
           .border = colorSpecFromRole(ColorRole::Surface),
           .borderWidth = scaled(Style::borderWidth * 1.5F),
           .minWidth = badgeSize,
           .minHeight = badgeSize,
           .visible = false,
           .participatesInLayout = false},
          ui::label(
              {.out = &m_view.unreadCount,
               .fontSize = scaled(control_center::kBadgeFontSize),
               .fontWeight = FontWeight::Bold,
               .color = colorSpecFromRole(ColorRole::OnPrimary)}
          )
      )
  );
  auto* bellGlyph = bell.get();
  auto notices = ui::row(
      {.align = FlexAlign::Center,
       .gap = scaled(Style::spaceMd),
       .paddingH = scaled(Style::spaceXs),
       .minHeight = scaled(Style::controlHeightLg),
       .visible = visible("notifications")},
      std::move(bell),
      ui::column(
          {.align = FlexAlign::Stretch, .gap = scaled(control_center::kCompactTextGap), .flexGrow = 1.0F},
          ui::row(
              {.align = FlexAlign::Center, .gap = scaled(Style::spaceSm)},
              line(&m_view.summary, scaled(Style::fontSizeTitle), FontWeight::SemiBold),
              ui::label(
                  {.out = &m_view.age,
                   .fontSize = scaled(Style::fontSizeCaption),
                   .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
              )
          ),
          ui::label(
              {.out = &m_view.site,
               .fontSize = scaled(Style::fontSizeCaption),
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 1,
               .visible = false}
          ),
          ui::label(
              {.out = &m_view.detail,
               .fontSize = scaled(Style::fontSizeBody),
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 1}
          )
      ),
      ui::glyph({.out = &chevron, .glyph = "chevron-right", .glyphSize = scaled(Style::baseGlyphSize)})
  );
  link(
      *notices, "notifications",
      {{bellGlyph, ColorRole::Primary},
       {m_view.summary},
       {m_view.age, ColorRole::OnSurfaceVariant},
       {m_view.site, ColorRole::OnSurfaceVariant},
       {m_view.detail, ColorRole::OnSurfaceVariant},
       {chevron}}
  );
  column->addChild(std::move(notices));

  // Keep the entire summary clickable while anchoring its labels at the bottom.
  auto system = ui::column(
      {.align = FlexAlign::Stretch,
       .justify = FlexJustify::SpaceBetween,
       .gap = scaled(Style::spaceMd),
       .minHeight = scaled(Style::controlHeightLg),
       .visible = showSystem}
  );
  system->addChild(ui::separator({}));
  Glyph* activity = nullptr;
  std::vector<ItemPart> systemParts;
  systemParts.reserve(10);
  auto metric = [this, compact = narrow(), &systemParts](std::string name, Label*& value) {
    Label* caption = nullptr;
    auto row = ui::row(
        {.align = FlexAlign::Center, .gap = scaled(compact ? control_center::kCompactTextGap : Style::spaceXs)},
        ui::label(
            {.out = &caption,
             .text = std::move(name),
             .fontSize = scaled(compact ? Style::fontSizeMini : Style::fontSizeCaption),
             .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
             .maxLines = 1}
        ),
        ui::label(
            {.out = &value,
             .fontSize = scaled(compact ? Style::fontSizeCaption : Style::fontSizeBody),
             .fontWeight = FontWeight::SemiBold,
             .maxLines = 1}
        )
    );
    systemParts.push_back({caption, ColorRole::OnSurfaceVariant});
    systemParts.push_back({value});
    return row;
  };
  system->addChild(
      ui::row(
          {.align = FlexAlign::Center,
           .justify = FlexJustify::SpaceBetween,
           .paddingH = scaled(Style::spaceXs),
           .minHeight = scaled(
               alignWithMedia ? control_center::kRowGlyphSize + control_center::kCompactTextGap : Style::controlHeight
           )},
          ui::glyph(
              {.out = &activity,
               .glyph = "activity-heartbeat",
               .glyphSize = scaled(control_center::kRowGlyphSize),
               .color = colorSpecFromRole(ColorRole::Primary)}
          ),
          metric("CPU", m_view.usage[0]), metric("RAM", m_view.usage[1]), metric("GPU", m_view.usage[2]),
          metric(i18n::tr("control-center.home.uptime"), m_view.uptime),
          ui::glyph({.out = &chevron, .glyph = "chevron-right", .glyphSize = scaled(Style::baseGlyphSize)})
      )
  );
  systemParts.push_back({activity, ColorRole::Primary});
  systemParts.push_back({chevron});
  link(*system, "system", std::move(systemParts));
  column->addChild(std::move(system));
  return column;
}

void HomeTab::syncUptime() {
  if (!visible("system")) {
    return;
  }
  if (const auto uptime = systemUptime()) {
    const std::chrono::hh_mm_ss elapsed(*uptime);
    m_view.uptime->setText(std::format("{:02}:{:02}", elapsed.hours().count(), elapsed.minutes().count()));
  } else {
    m_view.uptime->setText("—");
  }
}

void HomeTab::syncGlance() {
  const auto* config = m_services.config ? &m_services.config->config() : nullptr;
  const auto* timeFormat = config ? config->shell.timeFormat.c_str() : "%H:%M";
  m_view.time->setText(formatLocalTime(timeFormat));
  m_view.date->setText(formatLocalTime(config ? config->shell.dateFormat.c_str() : "%A, %d %B"));
  const CalendarEvent* next = nullptr;
  if (m_services.calendar && visible("calendar")) {
    const auto now = std::chrono::system_clock::now();
    for (const auto& event : m_services.calendar->snapshot().events) {
      if (!event.declined && event.end > now && (!next || event.start < next->start)) {
        next = &event;
      }
    }
  }
  m_view.eventRow->setVisible(next != nullptr);
  m_view.event->setText(next ? next->title : "");
  std::string when;
  if (next) {
    const auto start = std::chrono::system_clock::to_time_t(next->start);
    if (formatLocalUnixTime(start, "%F") != formatLocalTime("%F")) {
      when = formatLocalUnixTime(start, "%a %d ");
    }
    when += next->allDay ? i18n::tr("control-center.calendar.all-day") : formatLocalUnixTime(start, timeFormat);
  }
  m_view.eventTime->setText(when);

  if (m_services.notifications && !m_services.notifications->history().empty()) {
    const auto& history = m_services.notifications->history();
    const auto& latest = history.back().notification;
    const auto unread = std::ranges::count(history, false, &NotificationHistoryEntry::seen);
    m_view.unreadBadge->setVisible(unread > 0);
    m_view.unreadCount->setText(std::to_string(unread));
    const auto text = notificationDisplayText(latest);
    m_view.summary->setText(text.summary.empty() ? latest.appName : text.summary);
    m_view.site->setText(text.site);
    m_view.site->setVisible(!text.site.empty());
    const auto& detail = text.body.empty() ? latest.appName : text.body;
    m_view.detail->setText(detail);
    m_view.detail->setVisible(!detail.empty() && detail != text.summary);
    m_view.age->setText(
        latest.receivedWallClock ? formatTimeAgo(*latest.receivedWallClock) : formatElapsedSince(latest.receivedTime)
    );
  } else {
    m_view.unreadBadge->setVisible(false);
    m_view.summary->setText(i18n::tr("control-center.home.no-notifications"));
    m_view.site->setVisible(false);
    m_view.detail->setVisible(false);
    m_view.age->setText("");
  }

  const auto stats = m_services.sysmon && visible("system") ? m_services.sysmon->latest() : SystemStats{};
  m_view.usage[0]->setText(stats.sampledAt.time_since_epoch().count() ? percent(stats.cpuUsagePercent) : "—");
  m_view.usage[1]->setText(stats.ramTotalMb ? percent(stats.ramUsagePercent) : "—");
  m_view.usage[2]->setText(stats.gpuUsagePercent ? percent(*stats.gpuUsagePercent) : "—");
}

std::unique_ptr<Flex> HomeTab::shortcuts() {
  const auto scale = contentScale();
  const auto* config = m_services.config ? &m_services.config->config().controlCenter : nullptr;
  const auto entries = config ? config->shortcuts : defaultControlCenterShortcuts();
  // Keep the plugin runtimes across view changes, unless their configuration changed.
  auto previous = std::move(m_tiles);
  m_tiles.clear();
  if (m_services.config && m_plugins != m_services.config->config().plugins) {
    previous.clear();
    m_plugins = m_services.config->config().plugins;
  }
  for (const auto& entry : entries) {
    if (m_services.config && !ShortcutRegistry::isAvailable(entry.type, m_services.config->config())) {
      continue;
    }
    const auto reusable = std::ranges::find_if(previous, [&](const Tile& tile) {
      return tile.shortcut && tile.shortcut->id() == entry.type;
    });
    auto shortcut = reusable == previous.end() ? ShortcutRegistry::create(entry.type, m_services.shortcutServices())
                                               : std::move(reusable->shortcut);
    if (shortcut) {
      m_tiles.push_back({std::move(shortcut)});
    }
  }
  const auto pages = (m_tiles.size() + kTilesPerPage - 1) / kTilesPerPage;
  const bool paged = pages > 1;
  const bool labels = config && config->showShortcutLabels;
  auto row = ui::row(
      {.align = FlexAlign::Center,
       .justify = FlexJustify::Center,
       .gap = scaled(paged ? Style::spaceXs : Style::spaceMd)}
  );
  const auto changePage = [this, pages](std::size_t delta) {
    m_page = (m_page + delta) % pages;
    syncShortcuts();
    PanelManager::instance().refresh();
  };
  if (paged) {
    row->addChild(iconButton(scale, "chevron-left", [changePage, pages] { changePage(pages - 1); }));
  }
  const float size = scaled((paged ? Style::controlHeight : Style::controlHeightLg) - (narrow() ? Style::spaceXs : 0));
  for (auto& tile : m_tiles) {
    auto* shortcut = tile.shortcut.get();
    auto button = ui::button(
        {.out = &tile.button,
         .glyph = shortcut->displayIcon(),
         .glyphSize = scaled(control_center::kRowGlyphSize),
         .controlHeight = size,
         .variant = ButtonVariant::Ghost,
         .tooltip = shortcut->displayLabel(),
         .padding = 0,
         .styleRadius = Style::radiusLg,
         .styleRadiusScale = scale,
         .width = size,
         .height = size,
         .onClick =
             [shortcut] {
               shortcut->onClick();
               PanelManager::instance().refresh();
             },
         .onRightClick = [shortcut] { shortcut->onRightClick(); }}
    );
    button->inputArea()->setOnAxis([shortcut](const auto& data) {
      if (const auto steps = data.scrollSteps(); steps != 0) {
        shortcut->onScroll(steps > 0 ? -1 : 1);
      }
    });
    if (labels) {
      auto wrapper = ui::column(
          {.align = FlexAlign::Center, .gap = scaled(control_center::kCompactTextGap)}, std::move(button),
          ui::label({.out = &tile.label, .fontSize = scaled(Style::fontSizeMini), .maxWidth = size, .maxLines = 1})
      );
      row->addChild(std::move(wrapper));
    } else {
      row->addChild(std::move(button));
    }
  }
  if (paged) {
    row->addChild(iconButton(scale, "chevron-right", [changePage] { changePage(1); }));
  }
  return row;
}

void HomeTab::syncShortcuts() {
  for (std::size_t i = 0; i < m_tiles.size(); ++i) {
    auto& tile = m_tiles[i];
    const auto& shortcut = *tile.shortcut;
    auto* button = tile.button;
    auto* cell = tile.label ? button->parent() : button;
    cell->setVisible(i / kTilesPerPage == m_page);
    const bool enabled = shortcut.enabled();
    const bool active = enabled && shortcut.isToggle() && shortcut.active();
    if (tile.active != active) {
      auto buttonColors = Button::defaultPalette(active ? ButtonVariant::Primary : ButtonVariant::Default);
      buttonColors.borderWidth = 0;
      if (!active) {
        buttonColors.normal.bg = colorSpecFromRole(ColorRole::SurfaceContainerHigh);
      }
      button->setCustomPalette(buttonColors);
      tile.active = active;
    }
    button->setSurfaceOpacity(active ? 1.0F : panelCardOpacity());
    button->setEnabled(enabled);
    button->setGlyph(shortcut.displayIcon());
    button->setTooltip(shortcut.displayLabel());
    if (tile.label) {
      tile.label->setText(shortcut.displayLabel());
    }
  }
}

std::unique_ptr<Flex> HomeTab::levelRow(std::size_t index) {
  auto& level = m_view.levels[index];
  const auto scale = contentScale();
  const bool mic = index == 1;
  auto row = ui::row({.align = FlexAlign::Center, .gap = scaled(Style::spaceSm)});
  auto icon = iconButton(
      scale, mic ? "microphone" : "volume",
      [this, mic] {
        if (auto* audio = m_services.audio) {
          const auto* node = mic ? audio->defaultSource() : audio->defaultSink();
          if (node && node->available) {
            if (mic) {
              audio->setMicMuted(!node->muted);
            } else {
              audio->setMuted(!node->muted);
            }
          }
        }
      },
      &level.icon
  );
  row->addChild(std::move(icon));
  row->addChild(control_center::volumeSlider(scale, &level.slider, 1.0, [this, index, mic](double value) {
    if (m_syncingLevels) {
      return;
    }
    m_view.levels[index].value->setText(percent(value * 100.0));
    if (auto* audio = m_services.audio) {
      if (mic) {
        audio->setMicVolume(static_cast<float>(value));
      } else {
        audio->setVolume(static_cast<float>(value));
      }
    }
  }));
  auto slot = ui::row(
      {.align = FlexAlign::Center,
       .justify = FlexJustify::Center,
       .width = scaled(control_center::kVolumeLabelWidth),
       .height = scaled(Style::controlHeightSm)}
  );
  slot->addChild(
      ui::label(
          {.out = &level.value,
           .fontSize = scaled(Style::fontSizeBody),
           .fontWeight = FontWeight::Medium,
           .maxLines = 1}
      )
  );
  auto settings = iconButton(scale, "adjustments-horizontal", [] { openView("audio"); });
  settings->setSize(scaled(control_center::kVolumeLabelWidth), scaled(Style::controlHeightSm));
  settings->setParticipatesInLayout(false);
  settings->setOpacity(0);
  configureOverlayButton(*settings);
  settings->setTooltip(i18n::tr("control-center.tabs.audio"));
  level.overlay = {level.value, settings.get()};
  slot->addChild(std::move(settings));
  row->addChild(std::move(slot));
  return row;
}

bool HomeTab::dragging() const {
  return std::ranges::any_of(m_view.levels, [](const Level& level) {
    return level.slider && level.slider->dragging();
  });
}

void HomeTab::syncLevels() {
  const float maximum = m_services.config ? maxAudioVolume(m_services.config->config().audio) : 1.0F;
  for (std::size_t i = 0; i < m_view.levels.size(); ++i) {
    const auto& level = m_view.levels[i];
    if (!level.slider) {
      continue;
    }
    const auto* audio = m_services.audio;
    const auto* node = audio ? (i == 0 ? audio->defaultSink() : audio->defaultSource()) : nullptr;
    const bool available = node && node->available;
    const double value = available ? node->volume : 0;
    level.icon->setGlyph(
        i == 0 ? (node && node->muted ? "volume-off" : "volume")
               : (node && node->muted ? "microphone-off" : "microphone")
    );
    level.icon->setEnabled(available);
    level.slider->setEnabled(available);
    level.slider->setOpacity(available && node && node->muted ? 0.45F : 1.0F);
    if (!level.slider->dragging()) {
      m_syncingLevels = true;
      level.slider->setRange(0, maximum);
      level.slider->setValue(value);
      m_syncingLevels = false;
      level.value->setText(available ? percent(value * 100.0) : "—");
    }
  }
}

std::unique_ptr<Flex> HomeTab::media() {
  const auto scale = contentScale();
  auto card = ui::row(
      {.out = &m_view.mediaCard,
       .align = FlexAlign::Center,
       .gap = scaled(Style::spaceMd),
       .paddingH = scaled(Style::spaceMd),
       .height = scaled(kArtworkSize + 2 * Style::spaceMd),
       .visible = visible("media")}
  );
  card->addChild(picture(m_view.art, "music", kArtworkSize, Style::radiusLg));
  auto info = ui::column(
      {.align = FlexAlign::Stretch, .gap = scaled(Style::spaceXs), .flexGrow = 1.0F},
      ui::label(
          {.out = &m_view.title,
           .fontSize = scaled(Style::fontSizeTitle),
           .fontWeight = FontWeight::Bold,
           .maxLines = 1}
      ),
      ui::label(
          {.out = &m_view.artist,
           .fontSize = scaled(Style::fontSizeBody),
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
           .maxLines = 1}
      )
  );
  m_view.playback.content = card->addChild(std::move(info));
  auto* target = link(
      *card, "media", {{m_view.title}, {m_view.artist, ColorRole::OnSurfaceVariant}},
      colorSpecFromRole(ColorRole::SurfaceContainerHigh, panelCardOpacity())
  );
  if (!target) {
    return card;
  }
  auto controls = ui::row(
      {.align = FlexAlign::Center,
       .justify = FlexJustify::Center,
       .gap = scaled(Style::spaceLg),
       .opacity = 0.0F,
       .participatesInLayout = false}
  );
  controls->setHitTestVisible(false);
  m_view.blurredTrack = controls->addChild(blurredTrack(*m_view.playback.content, scaled(Style::spaceXs * 0.25F)));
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
  // Gaps in the controls must hit the same card target that revealed them.
  m_view.playback.controls = target->addChild(std::move(controls));
  return card;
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

std::unique_ptr<Flex> HomeTab::controls() {
  const auto scale = contentScale();
  auto column = ui::column(
      {.align = FlexAlign::Stretch,
       .justify = FlexJustify::SpaceBetween,
       .paddingV = scaled(kColumnInset),
       .flexGrow = 1.0F}
  );
  auto profile = ui::row(
      {.align = FlexAlign::Center, .gap = scaled(Style::spaceMd)},
      picture(m_view.avatar, "user", kAvatarSize, kAvatarSize / 2),
      ui::column(
          {.align = FlexAlign::Stretch,
           .justify = FlexJustify::Center,
           .height = scaled(kAvatarSize),
           .flexGrow = 1.0F},
          ui::label(
              {.text = sessionDisplayName(),
               .fontSize = scaled(Style::fontSizeTitle),
               .fontWeight = FontWeight::Bold,
               .maxLines = 1}
          ),
          ui::label(
              {.text = hostName(),
               .fontSize = scaled(Style::fontSizeCaption),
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
  column->addChild(std::move(profile));
  column->addChild(shortcuts());
  if (visible("audio")) {
    column->addChild(
        ui::column(
            {.align = FlexAlign::Stretch, .gap = scaled(Style::spaceLg)}, ui::separator({}), levelRow(0), levelRow(1)
        )
    );
  }
  column->addChild(media());
  return column;
}

std::unique_ptr<Flex> HomeTab::create() {
  auto row = ui::row({.out = &m_view.root, .align = FlexAlign::Stretch, .gap = scaled(Style::panelPadding)});
  row->addChild(glance());
  row->addChild(ui::separator({}));
  row->addChild(controls());
  return row;
}

void HomeTab::doLayout(Renderer& renderer, float width, float height) {
  auto& view = m_view;
  view.root->setSize(width, height);
  view.root->layout(renderer);
  auto* badge = view.unreadBadge;
  auto* bell = badge->parent();
  if (badge->visible()) {
    badge->layout(renderer);
    const float overhang = badge->height() * 0.5F;
    const float x = Style::rtl() ? -overhang : bell->width() + overhang - badge->width();
    badge->setPosition(x, -overhang);
  }
  // The badge extends above the bell without participating in the row layout.
  bell->setTranslate(0, badge->visible() ? -badge->y() * 0.5F : 0);
  for (auto [row, area] : view.links) {
    area->setFrameSize(row->width(), row->height());
  }
  if (view.mediaCard && view.mediaCard->visible()) {
    auto& playback = view.playback;
    playback.controls->setPosition(playback.content->x(), 0);
    playback.controls->setSize(playback.content->width(), view.mediaCard->height());
    view.blurredTrack->setPosition(0, playback.content->y());
    playback.controls->layout(renderer);
  }
  for (const auto& level : view.levels) {
    if (level.overlay.controls) {
      level.overlay.controls->layout(renderer);
    }
  }
  view.wallpaper->setSize(view.preview->width(), view.preview->height());
  view.wallpaper->layout(renderer);
}

void HomeTab::Overlay::reveal(bool show) {
  if (show == revealed) {
    return;
  }
  revealed = show;
  const auto fade = [label = content, actions = controls](float value) {
    label->setOpacity(1.0F - value);
    actions->setOpacity(value);
  };
  if (auto* animations = controls->animationManager()) {
    animations->cancelForOwner(content);
    animations->animate(
        controls->opacity(), show ? 1.0F : 0.0F, Style::animFast, Easing::EaseInOutQuad, fade, {}, content
    );
  } else {
    fade(show ? 1.0F : 0.0F);
  }
}

void HomeTab::onFrameTick(float, Renderer&) {
  const auto& input = PanelManager::instance().inputDispatcher();
  const auto active = [&](const Node* target) {
    return isNodeInSubtree(input.hoveredArea(), target)
        || (InputDispatcher::keyboardModality() && isNodeInSubtree(input.focusedArea(), target));
  };
  for (auto& level : m_view.levels) {
    if (level.slider) {
      level.overlay.reveal(!level.slider->dragging() && active(level.overlay.controls));
    }
  }
  auto& playback = m_view.playback;
  if (playback.controls) {
    const bool show = playback.controls->visible() && active(m_view.mediaCard);
    m_view.blurredTrack->setVisible(show || playback.controls->opacity() > 0.0F);
    playback.controls->setHitTestVisible(show);
    playback.reveal(show);
  }
}

void HomeTab::doUpdate(Renderer& renderer) {
  if (!m_active || !m_view.root) {
    return;
  }
  syncGlance();
  syncShortcuts();
  syncLevels();
  if (m_view.playback.controls) {
    syncMedia(renderer);
  }
  const auto avatar =
      m_services.config ? shell::resolvedAvatarPath(m_services.accounts, m_services.config->config()) : "";
  m_view.avatar.load(renderer, avatar);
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
  m_view.preview->setAlign(empty ? FlexAlign::Center : FlexAlign::End);
  m_view.preview->setJustify(empty ? FlexJustify::Center : FlexJustify::End);
  m_view.wallpaperBadge->setVisible(!empty);
  m_view.emptyWallpaper->setVisible(empty);
}

void HomeTab::setActive(bool active) {
  if (m_active == active) {
    return;
  }
  m_active = active;
  if (active) {
    for (auto& tile : m_tiles) {
      tile.shortcut->onPanelOpen();
    }
    if (m_services.sysmon) {
      m_services.sysmon->retainGpuUsage();
    }
    syncUptime();
    m_clockTimer.startRepeating(std::chrono::seconds(1), [this] {
      syncUptime();
      PanelManager::instance().refreshPanel("control-center");
    });
  } else {
    m_clockTimer.stop();
    if (m_services.sysmon) {
      m_services.sysmon->releaseGpuUsage();
    }
    for (auto& tile : m_tiles) {
      tile.shortcut->onPanelClose();
    }
  }
}

void HomeTab::onClose() {
  setActive(false);
  m_view = {};
  for (auto& tile : m_tiles) {
    tile.button = nullptr;
    tile.label = nullptr;
  }
  m_page = 0;
}
