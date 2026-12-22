#include "shell/control_center/tabs/calendar_tab.h"

#include "calendar/calendar_service.h"
#include "config/config_service.h"
#include "core/ui_phase.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/calendar.h"
#include "render/animation/animation.h"
#include "render/animation/animation_manager.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "shell/calendar/calendar_view.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel_manager.h"
#include "system/desktop_entry_launch.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/scroll_view.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <wayland-client-protocol.h>

namespace {

  constexpr float kCalendarGridGap = Style::spaceSm;
  constexpr float kCalendarNavButtonSize = Style::controlHeight;
  constexpr float kCalendarWeekdayRowHeight = Style::fontSizeCaption + Style::spaceXs;
  constexpr float kCalendarHeaderHeight = Style::controlHeight;
  constexpr float kCalendarCellSizeMin = Style::controlHeightSm + Style::spaceXs;
  constexpr float kCalendarCellSizeMax = Style::controlHeightLg + Style::spaceXs;
  constexpr float kCalendarDayButtonSizeMax = Style::controlHeightLg;
  constexpr float kCalendarLayoutEpsilon = 0.5F;
  // Week-number column: a fraction of a day column so it stays visually subordinate, floored at the
  // width of the two digits it holds (as a multiple of the caption font size) so it can never clip.
  constexpr float kCalendarWeekColumnRatio = 0.55F;
  constexpr float kCalendarWeekColumnMinFontScale = 1.45F;

} // namespace

CalendarTab::CalendarTab(ConfigService* config, CalendarService* calendar, CompositorPlatform* platform)
    : m_config(config), m_calendar(calendar), m_platform(platform) {}

std::unique_ptr<Flex> CalendarTab::create() {
  const float scale = contentScale();

  if (m_calendar != nullptr) {
    m_changeCallback = m_calendar->addChangeCallback([this] {
      m_eventsDirty = true;
      PanelManager::instance().refresh();
    });
  }

  if (m_config != nullptr) {
    m_showEventsCard = m_config->config().controlCenter.calendarTab.showEventsCard;
    m_showWeekNumbers = m_config->config().controlCenter.calendarTab.showWeekNumbers;
    m_showEventsLocation = m_config->config().controlCenter.calendarTab.showEventsLocation;
  }

  auto tab = ui::row({
      .out = &m_rootLayout,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
  });

  auto calendarArea = ui::inputArea({});
  calendarArea->setFlexGrow(1.0F);
  calendarArea->setOnAxis([this](const InputArea::PointerData& data) {
    if (data.axis != WL_POINTER_AXIS_VERTICAL_SCROLL) {
      return;
    }
    const float steps = data.scrollSteps();
    if (steps == 0.0F) {
      return;
    }
    scrollToMonth(m_targetMonth + (steps > 0.0F ? 1 : -1));
  });
  m_calendarArea = calendarArea.get();

  auto calendarCard = ui::column({
      .out = &m_card,
      .align = FlexAlign::Stretch,
      .gap = kCalendarGridGap * scale,
      .padding = Style::spaceSm * scale,
  });

  auto header = ui::row({
      .out = &m_header,
      .align = FlexAlign::Center,
      .justify = FlexJustify::SpaceBetween,
      .gap = Style::spaceSm * scale,
      .minHeight = kCalendarHeaderHeight * scale,
  });

  auto previousSlot = ui::row(
      {.out = &m_previousSlot, .align = FlexAlign::Center, .justify = FlexJustify::Center},
      ui::button({
          .out = &m_previousButton,
          .glyph = Style::rtl() ? "chevron-right" : "chevron-left",
          .variant = ButtonVariant::Ghost,
          .minWidth = kCalendarNavButtonSize * scale,
          .minHeight = kCalendarNavButtonSize * scale,
          .onClick = [this] { scrollToMonth(m_targetMonth - 1); },
      })
  );
  header->addChild(std::move(previousSlot));

  auto monthWrap = ui::column({.out = &m_monthWrap, .clipChildren = true, .flexGrow = 1.0F});
  for (auto& page : m_pages) {
    monthWrap->addChild(
        ui::label({
            .out = &page.title,
            .fontSize = (Style::fontSizeTitle + Style::spaceXs) * scale,
            .fontWeight = FontWeight::Bold,
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .maxLines = 1,
            .participatesInLayout = false,
        })
    );
  }
  header->addChild(std::move(monthWrap));

  auto nextSlot = ui::row(
      {.out = &m_nextSlot, .align = FlexAlign::Center, .justify = FlexJustify::Center},
      ui::button({
          .out = &m_nextButton,
          .glyph = Style::rtl() ? "chevron-left" : "chevron-right",
          .variant = ButtonVariant::Ghost,
          .minWidth = kCalendarNavButtonSize * scale,
          .minHeight = kCalendarNavButtonSize * scale,
          .onClick = [this] { scrollToMonth(m_targetMonth + 1); },
      })
  );
  header->addChild(std::move(nextSlot));

  calendarCard->addChild(std::move(header));

  auto gridViewport = ui::column({
      .out = &m_gridViewport,
      .align = FlexAlign::Stretch,
      .gap = 0.0F,
      .clipChildren = true,
      .flexGrow = 1.0F,
  });
  for (auto& page : m_pages) {
    gridViewport->addChild(
        ui::column({
            .out = &page.grid,
            .align = FlexAlign::Stretch,
            .gap = kCalendarGridGap * scale,
            .participatesInLayout = false,
        })
    );
  }
  calendarCard->addChild(std::move(gridViewport));
  calendarArea->addChild(std::move(calendarCard));
  tab->addChild(std::move(calendarArea));

  auto eventsCard = ui::column(
      {.out = &m_eventsCard,
       .align = FlexAlign::Stretch,
       .gap = Style::spaceMd * scale,
       .padding = Style::spaceMd * scale,
       .flexGrow = 1.0F},
      ui::label({
          .out = &m_eventsTitle,
          .text = i18n::tr("control-center.calendar.events"),
          .fontSize = Style::fontSizeHeader * scale,
          .fontWeight = FontWeight::Bold,
          .color = colorSpecFromRole(ColorRole::OnSurface),
          .maxLines = 1,
      }),
      ui::scrollView({
          .out = &m_eventsScroll,
          .contentScale = scale,
          .fillWidth = true,
          .fillHeight = true,
          .flexGrow = 1.0F,
      })
  );
  eventsCard->setVisible(m_showEventsCard);

  tab->addChild(std::move(eventsCard));

  return tab;
}

std::unique_ptr<Flex> CalendarTab::createHeaderActions() {
  const float scale = contentScale();
  if (m_config != nullptr) {
    m_showEventsCard = m_config->config().controlCenter.calendarTab.showEventsCard;
  }
  return ui::row(
      {
          .align = FlexAlign::Center,
          .gap = Style::spaceSm * scale,
      },
      ui::button(
          {.text = i18n::tr("control-center.calendar.today"),
           .variant = ButtonVariant::Ghost,
           .onClick =
               [this] {
                 m_selected = {};
                 scrollToMonth(0);
               }}
      ),
      ui::button({
          .out = &m_toggleEventsCardButton,
          .glyph = m_showEventsCard ? "calendar-event" : "calendar-off",
          .selected = m_showEventsCard,
          .tooltip = i18n::tr("control-center.calendar.toggle-events-card"),
          .onClick = [this] { toggleEventsCard(); },
          .configure = [scale](Button& button) { control_center::configureHeaderButton(button, scale); },
      }),
      ui::button({
          .glyph = "settings",
          .tooltip = i18n::tr("control-center.calendar.settings"),
          .onClick = [] { PanelManager::instance().openSettingsWindow(pollen::desktop::ipc::calendar::page); },
          .configure = [scale](Button& button) { control_center::configureHeaderButton(button, scale); },
      })
  );
}

void CalendarTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_rootLayout == nullptr || m_card == nullptr || m_calendarArea == nullptr) {
    return;
  }

  m_rootLayout->setSize(contentWidth, bodyHeight);
  m_rootLayout->layout(renderer);
  m_card->setSize(m_calendarArea->width(), m_calendarArea->height());
  m_card->layout(renderer);

  const float innerWidth = std::max(0.0F, m_card->width() - (m_card->paddingLeft() + m_card->paddingRight()));
  const float innerHeight = std::max(0.0F, m_card->height() - (m_card->paddingTop() + m_card->paddingBottom()));
  const auto today = calendar_view::stateForOffset(0).current;
  if (!m_selected.valid()) {
    m_selected = today;
    m_eventsDirty = true;
  }

  const bool sizeChanged = std::abs(innerWidth - m_lastInnerWidth) >= kCalendarLayoutEpsilon
      || std::abs(innerHeight - m_lastInnerHeight) >= kCalendarLayoutEpsilon;
  if (sizeChanged || today != m_lastToday || m_eventsDirty) {
    m_lastInnerWidth = innerWidth;
    m_lastInnerHeight = innerHeight;
    m_lastToday = today;
    m_eventsDirty = false;
    for (auto& page : m_pages) {
      page.offset.reset();
    }
    rebuildEventList(contentScale());
  }

  layoutMonths(renderer);
  m_rootLayout->layout(renderer);
}

void CalendarTab::setActive(bool active) {
  if (!active) {
    cancelMonthSlide();
    m_eventFadeTimer.stop();
    return;
  }
  m_targetMonth = 0;
  m_monthPosition = 0.0F;
  m_selected = {};
  if (!m_eventFadeTimer.active()) {
    m_eventFadeTimer.startRepeating(std::chrono::minutes{1}, [this] {
      m_eventsDirty = true;
      PanelManager::instance().refresh();
    });
  }
}

void CalendarTab::onClose() {
  if (m_calendar && m_changeCallback) {
    m_calendar->removeChangeCallback(m_changeCallback);
    m_changeCallback = 0;
  }
  m_eventFadeTimer.stop();
  cancelMonthSlide();
  m_rootLayout = nullptr;
  m_calendarArea = nullptr;
  m_card = nullptr;
  m_header = nullptr;
  m_previousSlot = nullptr;
  m_nextSlot = nullptr;
  m_monthWrap = nullptr;
  m_previousButton = nullptr;
  m_nextButton = nullptr;
  m_toggleEventsCardButton = nullptr;
  m_gridViewport = nullptr;
  m_pages = {};
  m_eventsCard = nullptr;
  m_eventsTitle = nullptr;
  m_eventsScroll = nullptr;
}

void CalendarTab::cancelMonthSlide() {
  if (m_monthSlideAnimId != 0 && m_gridViewport && m_gridViewport->animationManager()) {
    m_gridViewport->animationManager()->cancel(m_monthSlideAnimId);
  }
  m_monthSlideAnimId = 0;
}

void CalendarTab::scrollToMonth(int offset) {
  cancelMonthSlide();
  m_targetMonth = offset;
  const auto target = static_cast<float>(offset);
  auto* animations = m_gridViewport->animationManager();
  if (!animations || m_monthPosition == target) {
    m_monthPosition = target;
    PanelManager::instance().requestLayout();
    return;
  }

  // Scroll from the visible position, even if an earlier click is still in flight.
  const float distance = std::abs(target - m_monthPosition);
  const float duration = Style::animFast * (1.0F + 0.5F * std::min(distance, 4.0F));
  m_monthSlideAnimId = animations->animate(
      0.0F, 1.0F, duration, Easing::EaseInOutQuad,
      [this, from = m_monthPosition, target](float t) {
        m_monthPosition = std::lerp(from, target, t);
        PanelManager::instance().requestLayout();
      },
      {}, m_gridViewport
  );
  PanelManager::instance().requestFrameTick();
}

void CalendarTab::layoutMonths(Renderer& renderer) {
  const bool moving = m_monthPosition != static_cast<float>(m_targetMonth);
  m_gridViewport->setHitTestVisible(!moving);
  m_gridViewport->setExcludeSubtreeFromTabOrder(moving);

  // Adjacent months alternate slots so only the page entering the viewport needs building.
  const int first = static_cast<int>(std::floor(m_monthPosition));
  const int last = static_cast<int>(std::ceil(m_monthPosition));
  for (int offset = first; offset <= first + 1; ++offset) {
    auto& page = m_pages[offset % 2 == 0 ? 0 : 1];
    const bool visible = offset <= last;
    page.grid->setVisible(visible);
    page.title->setVisible(visible);
    if (!visible) {
      continue;
    }
    if (page.offset != offset) {
      rebuildMonth(page, offset);
      page.grid->layout(renderer);
      page.title->measure(renderer);
      page.offset = offset;
    }

    const float shift = (static_cast<float>(offset) - m_monthPosition) * (Style::rtl() ? -1.0F : 1.0F);
    page.grid->setPosition(std::round(shift * m_gridViewport->width()), 0.0F);
    page.title->setPosition(
        std::round((m_monthWrap->width() - page.title->width()) * 0.5F + shift * m_monthWrap->width()),
        std::round((m_monthWrap->height() - page.title->height()) * 0.5F)
    );
  }
}

void CalendarTab::rebuildMonth(MonthPage& page, int offset) {
  uiAssertNotRendering("CalendarTab::rebuildMonth");
  const float scale = contentScale();
  const float innerWidth = m_lastInnerWidth;
  const float innerHeight = m_lastInnerHeight;
  const float navWidth = kCalendarNavButtonSize * scale * 2.0F + Style::spaceSm * scale * 2.0F;
  const float monthWidth = std::max(0.0F, innerWidth - navWidth);
  const float gridHeightAvailable =
      std::max(0.0F, innerHeight - kCalendarHeaderHeight * scale - kCalendarGridGap * scale);
  const float weekdayHeight = kCalendarWeekdayRowHeight * scale;
  const float dayCellHeight = std::clamp(
      (gridHeightAvailable - weekdayHeight - kCalendarGridGap * scale * 6.0F) / 6.0F, kCalendarCellSizeMin * scale,
      kCalendarCellSizeMax * scale
  );

  // The week-number column takes its share of the row before the day columns split the rest. It is
  // inset from the divider by one grid gap, which reads as balanced against the card padding on its
  // other side without spending a full card padding's worth of width on a two-digit number.
  const float weekLaneInset = m_showWeekNumbers ? kCalendarGridGap * scale : 0.0F;
  const float weekDividerWidth = m_showWeekNumbers ? std::round(Style::borderWidth * scale) : 0.0F;
  const float weekLaneOverhead = m_showWeekNumbers ? weekLaneInset + weekDividerWidth + kCalendarGridGap * scale : 0.0F;
  // Solve for a day column that leaves the week column its fraction, then floor the week column at the
  // width of its text and give the day grid whatever is actually left.
  const float provisionalDayColumn = std::max(
      0.0F,
      (innerWidth - kCalendarGridGap * scale * 6.0F - weekLaneOverhead)
          / (m_showWeekNumbers ? 7.0F + kCalendarWeekColumnRatio : 7.0F)
  );
  const float weekColumnWidth = m_showWeekNumbers
      ? std::max(
            std::round(provisionalDayColumn * kCalendarWeekColumnRatio),
            std::round(Style::fontSizeCaption * scale * kCalendarWeekColumnMinFontScale)
        )
      : 0.0F;
  const float dayGridWidth = std::max(0.0F, innerWidth - weekColumnWidth - weekLaneOverhead);
  const float dayColumnWidth = std::max(0.0F, (dayGridWidth - kCalendarGridGap * scale * 6.0F) / 7.0F);
  // Reserve a fixed strip under each day number for event indicator dots so all cells stay aligned.
  const float dotDiameter = std::round(Style::spaceXs * scale);
  const float dotGap = std::round(control_center::kCompactTextGap * scale);
  const float dotStripHeight = dotDiameter;
  const float buttonBudget = std::max(0.0F, dayCellHeight - dotStripHeight - dotGap);
  const float dayButtonSize = std::floor(std::min({buttonBudget, dayColumnWidth, kCalendarDayButtonSizeMax * scale}));

  if (m_header != nullptr) {
    m_header->setSize(innerWidth, kCalendarHeaderHeight * scale);
  }
  if (m_previousSlot != nullptr) {
    m_previousSlot->setSize(kCalendarNavButtonSize * scale, kCalendarHeaderHeight * scale);
  }
  if (m_nextSlot != nullptr) {
    m_nextSlot->setSize(kCalendarNavButtonSize * scale, kCalendarHeaderHeight * scale);
  }
  if (m_previousButton != nullptr) {
    m_previousButton->setSize(kCalendarNavButtonSize * scale, kCalendarNavButtonSize * scale);
  }
  if (m_nextButton != nullptr) {
    m_nextButton->setSize(kCalendarNavButtonSize * scale, kCalendarNavButtonSize * scale);
  }
  if (m_monthWrap != nullptr) {
    m_monthWrap->setSize(monthWidth, kCalendarHeaderHeight * scale);
  }
  page.title->setMaxWidth(monthWidth);
  calendar_view::rebuildMonth({
      .grid = *page.grid,
      .monthLabel = *page.title,
      .snapshot = m_calendar != nullptr ? &m_calendar->snapshot() : nullptr,
      .selected = m_selected,
      .monthOffset = offset,
      .showWeekNumbers = m_showWeekNumbers,
      .scale = scale,
      .layout =
          {
              .width = innerWidth,
              .weekdayHeight = weekdayHeight,
              .dayCellHeight = dayCellHeight,
              .dayButtonSize = dayButtonSize,
              .gap = kCalendarGridGap * scale,
              .dotDiameter = dotDiameter,
              .dotGap = dotGap,
              .weekColumnWidth = weekColumnWidth,
              .weekLaneInset = weekLaneInset,
              .weekDividerWidth = weekDividerWidth,
              .weekDaysGap = m_showWeekNumbers ? kCalendarGridGap * scale : 0.0F,
          },
      .onDateSelected =
          [this](calendar_view::Date date, int monthShift) {
            m_selected = date;
            m_eventsDirty = true;
            if (monthShift != 0) {
              scrollToMonth(m_targetMonth + monthShift);
            } else {
              PanelManager::instance().refresh();
            }
          },
      .onDateRightClicked =
          [](calendar_view::Date) {
            if (desktop_entry_launch::launchDefaultForMimeType("text/calendar")) {
              PanelManager::instance().closePanel();
            }
          },
  });

  m_gridViewport->setSize(innerWidth, page.grid->height());
}

void CalendarTab::rebuildEventList(float scale) {
  if (m_eventsScroll == nullptr || m_config == nullptr) {
    return;
  }
  const auto& calendarConfig = m_config->config().calendar;
  const auto& tabConfig = m_config->config().controlCenter.calendarTab;
  calendar_view::rebuildEventList({
      .scroll = *m_eventsScroll,
      .title = m_eventsTitle,
      .snapshot = m_calendar != nullptr ? &m_calendar->snapshot() : nullptr,
      .selected = m_selected,
      .scale = scale,
      .showEventsLocation = m_showEventsLocation,
      .dateFormat = calendarConfig.eventDateFormat,
      .timeFormat = calendarConfig.eventTimeFormat,
      .state = &m_eventListState,
      .platform = m_platform,
      .hidePastEvents = tabConfig.hidePastEvents,
      .pastEventsThresholdMinutes = tabConfig.pastEventsThresholdMinutes,
      .onToggleHiddenPast =
          [this] {
            m_eventsDirty = true;
            PanelManager::instance().refresh();
          },
      .requestRedraw = [] { PanelManager::instance().requestRedraw(); },
  });
}

void CalendarTab::toggleEventsCard() {
  m_showEventsCard = !m_showEventsCard;
  if (m_config != nullptr) {
    m_config->setOverride({"control_center", "calendar", "show_events_card"}, m_showEventsCard);
  }
  if (m_toggleEventsCardButton != nullptr) {
    m_toggleEventsCardButton->setGlyph(m_showEventsCard ? "calendar-event" : "calendar-off");
    m_toggleEventsCardButton->setSelected(m_showEventsCard);
  }
  if (m_eventsCard != nullptr) {
    m_eventsCard->setVisible(m_showEventsCard);
  }
}
