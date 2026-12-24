#pragma once

#include "core/timer_manager.h"
#include "render/animation/animation_manager.h"
#include "shell/calendar/calendar_view.h"
#include "shell/control_center/tab.h"

#include <array>
#include <optional>

class Button;
class CalendarService;
namespace umbriel {
  class DesktopState;
}
class ConfigService;
class InputArea;
class Label;
class ScrollView;

class CalendarTab : public Tab {
public:
  explicit CalendarTab(
      ConfigService* config = nullptr, CalendarService* calendar = nullptr, umbriel::DesktopState* platform = nullptr
  );

  std::unique_ptr<Flex> create() override;
  std::unique_ptr<Flex> createHeaderActions() override;
  void setActive(bool active) override;
  void onClose() override;

private:
  struct MonthPage {
    Label* title = nullptr;
    Flex* grid = nullptr;
    std::optional<int> offset;
  };

  void scrollToMonth(int offset);
  void cancelMonthSlide();
  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void layoutMonths(Renderer& renderer);
  void rebuildMonth(MonthPage& page, int offset);
  void rebuildEventList(float scale);
  void toggleEventsCard();

  ConfigService* m_config = nullptr;
  CalendarService* m_calendar = nullptr;
  umbriel::DesktopState* m_platform = nullptr;
  std::uint64_t m_changeCallback = 0;
  bool m_eventsDirty = false;
  Flex* m_rootLayout = nullptr;
  Button* m_toggleEventsCardButton = nullptr;
  InputArea* m_calendarArea = nullptr;
  Flex* m_card = nullptr;
  Flex* m_header = nullptr;
  Flex* m_previousSlot = nullptr;
  Flex* m_nextSlot = nullptr;
  Flex* m_monthWrap = nullptr;
  Button* m_previousButton = nullptr;
  Button* m_nextButton = nullptr;
  Flex* m_gridViewport = nullptr;
  std::array<MonthPage, 2> m_pages;
  Flex* m_eventsCard = nullptr;
  Label* m_eventsTitle = nullptr;
  ScrollView* m_eventsScroll = nullptr;
  calendar_view::EventListState m_eventListState;
  calendar_view::Date m_selected;
  calendar_view::Date m_lastToday;
  int m_targetMonth = 0;
  float m_monthPosition = 0.0F;
  float m_lastInnerWidth = -1.0F;
  float m_lastInnerHeight = -1.0F;
  AnimationManager::Id m_monthSlideAnimId = 0;
  bool m_showEventsCard = true;
  bool m_showWeekNumbers = false;
  bool m_showEventsLocation = false;
  Timer m_eventFadeTimer;
};
