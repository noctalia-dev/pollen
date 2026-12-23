#include "notification/notification_manager.h"
#include "shell/control_center/tabs/notifications/history_model.h"
#include "test_check.h"

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

namespace {

  using Kind = NotificationDisplayItemKind;

  std::uint32_t add(NotificationManager& manager, std::string app, std::string summary) {
    return manager.addOrReplace({.appName = std::move(app), .summary = std::move(summary)});
  }

  void checkItems(const NotificationHistoryModel& model, const std::vector<std::pair<Kind, std::uint32_t>>& expected) {
    TEST_CHECK(model.items().size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
      TEST_CHECK(model.items()[i].kind == expected[i].first);
      TEST_CHECK(model.items()[i].notificationId == expected[i].second);
    }
  }

} // namespace

int main() {
  NotificationManager manager;
  NotificationHistoryModel model(manager);
  const auto now = WallClock::now();

  const auto chat1 = add(manager, "Test Chat", "one");
  const auto mail = add(manager, "Test Mail", "mail");
  const auto chat2 = add(manager, "Test Chat", "two");

  TEST_CHECK(model.refresh(true, now));
  TEST_CHECK(!model.refresh(true, now));
  checkItems(model, {{Kind::CollapsedGroup, chat2}, {Kind::Single, mail}});
  TEST_CHECK(model.items()[0].totalCount == 2);
  const std::string chat = model.items()[0].groupKey;

  model.toggleGroup(chat);
  TEST_CHECK(model.refresh(true, now));
  checkItems(
      model, {{Kind::GroupHeader, chat2}, {Kind::GroupChild, chat2}, {Kind::GroupChild, chat1}, {Kind::Single, mail}}
  );

  // A new message moves its group to the top and keeps it open.
  const auto chat3 = add(manager, "Test Chat", "three");
  TEST_CHECK(model.refresh(true, now));
  TEST_CHECK(model.items().size() == 5);
  TEST_CHECK(model.items()[0].kind == Kind::GroupHeader);
  TEST_CHECK((model.groupIds(chat, now) == std::vector<std::uint32_t>{chat1, chat2, chat3}));

  // Delete can run before the next rebuild.
  manager.removeHistoryEntry(mail);
  TEST_CHECK(model.dropVanished());
  TEST_CHECK(!model.dropVanished());
  TEST_CHECK(!model.indexOf(mail).has_value());

  // A group down to one message is no longer a group, and stays collapsed when it grows again.
  manager.removeHistoryEntry(chat1);
  manager.removeHistoryEntry(chat2);
  TEST_CHECK(model.refresh(true, now));
  checkItems(model, {{Kind::Single, chat3}});
  const auto chat4 = add(manager, "Test Chat", "four");
  TEST_CHECK(model.refresh(true, now));
  checkItems(model, {{Kind::CollapsedGroup, chat4}});

  TEST_CHECK(model.refresh(false, now));
  checkItems(model, {{Kind::Single, chat4}, {Kind::Single, chat3}});

  // Everything arrived today; seen from later days it moves to the other filters.
  const auto countAt = [&](NotificationHistoryFilter filter, WallTimePoint time) {
    model.setFilter(filter);
    TEST_CHECK(model.refresh(true, time));
    return model.items().size();
  };
  using Filter = NotificationHistoryFilter;
  std::time_t noonTime = WallClock::to_time_t(now);
  std::tm noonLocal{};
  localtime_r(&noonTime, &noonLocal);
  noonLocal.tm_hour = 12;
  const auto dayAfter = [&](int days) {
    std::tm day = noonLocal;
    day.tm_mday += days;
    day.tm_isdst = -1;
    return WallClock::from_time_t(mktime(&day));
  };
  TEST_CHECK(countAt(Filter::Today, dayAfter(0)) == 1);
  TEST_CHECK(countAt(Filter::Yesterday, dayAfter(0)) == 0);
  TEST_CHECK(countAt(Filter::Today, dayAfter(1)) == 0);
  TEST_CHECK(countAt(Filter::Yesterday, dayAfter(1)) == 1);
  TEST_CHECK((model.counts() == std::array<std::size_t, 4>{2, 0, 2, 0}));
  TEST_CHECK(countAt(Filter::Older, dayAfter(1)) == 0);
  TEST_CHECK(countAt(Filter::Older, dayAfter(2)) == 1);
  TEST_CHECK((model.counts() == std::array<std::size_t, 4>{2, 0, 0, 2}));
  TEST_CHECK(model.groupIds(chat, dayAfter(1)).empty());
}
