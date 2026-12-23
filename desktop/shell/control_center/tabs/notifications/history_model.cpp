#include "shell/control_center/tabs/notifications/history_model.h"

#include "notification/notification_display_name.h"
#include "notification/notification_manager.h"

#include <chrono>
#include <ctime>
#include <ranges>
#include <unordered_map>
#include <utility>

namespace {

  struct NotificationGroup {
    std::string groupKey;
    std::string appName;
    std::vector<uint32_t> entryIds;
  };

  std::int64_t relativeTimeSlotAt(WallTimePoint now) {
    return std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count() / 15;
  }

  bool matchesFilter(const NotificationHistoryEntry& e, NotificationHistoryFilter filter, WallTimePoint now) {
    if (filter == NotificationHistoryFilter::All) {
      return true;
    }
    if (!e.notification.receivedWallClock.has_value()) {
      return false;
    }
    const std::time_t entryT = WallClock::to_time_t(*e.notification.receivedWallClock);
    const std::time_t nowT = WallClock::to_time_t(now);
    std::tm entryL{};
    std::tm nowL{};
    localtime_r(&entryT, &entryL);
    localtime_r(&nowT, &nowL);
    const bool isToday = entryL.tm_year == nowL.tm_year && entryL.tm_yday == nowL.tm_yday;
    std::tm yRef = nowL;
    yRef.tm_hour = 12;
    yRef.tm_min = 0;
    yRef.tm_sec = 0;
    yRef.tm_mday -= 1;
    mktime(&yRef);
    const bool isYesterday = entryL.tm_year == yRef.tm_year && entryL.tm_yday == yRef.tm_yday;

    if (filter == NotificationHistoryFilter::Today) {
      return isToday;
    }
    if (filter == NotificationHistoryFilter::Yesterday) {
      return isYesterday;
    }
    return !isToday && !isYesterday;
  }

} // namespace

bool NotificationHistoryModel::refresh(bool groupByApp, WallTimePoint now) {
  const std::uint64_t serial = m_notifications.changeSerial();
  const std::int64_t relativeTimeSlot = relativeTimeSlotAt(now);
  if (!m_stale && serial == m_serial && relativeTimeSlot == m_relativeTimeSlot && groupByApp == m_groupByApp) {
    return false;
  }

  m_items.reserve(m_notifications.history().size());

  if (!groupByApp) {
    m_expandedGroupKeys.clear();
    m_items.clear();
    for (const auto& historyEntry : std::views::reverse(m_notifications.history())) {
      if (matchesFilter(historyEntry, m_filter, now)) {
        m_items.push_back({.notificationId = historyEntry.notification.id});
      }
    }
  } else {
    std::vector<NotificationGroup> groups;
    std::unordered_map<std::string, std::size_t> groupIndexMap;

    for (const auto& historyEntry : std::views::reverse(m_notifications.history())) {
      if (!matchesFilter(historyEntry, m_filter, now)) {
        continue;
      }
      std::string key = notificationGroupKey(historyEntry.notification);
      auto it = groupIndexMap.find(key);
      if (it == groupIndexMap.end()) {
        groupIndexMap[key] = groups.size();
        groups.push_back(
            NotificationGroup{
                .groupKey = key,
                .appName = notificationDisplayAppName(historyEntry.notification),
                .entryIds = {historyEntry.notification.id},
            }
        );
      } else {
        groups[it->second].entryIds.push_back(historyEntry.notification.id);
      }
    }

    std::erase_if(m_expandedGroupKeys, [&](const std::string& key) {
      auto it = groupIndexMap.find(key);
      return it == groupIndexMap.end() || groups[it->second].entryIds.size() <= 1;
    });

    m_items.clear();
    for (const auto& group : groups) {
      if (group.entryIds.size() == 1) {
        m_items.push_back({.notificationId = group.entryIds.front()});
        continue;
      }
      const bool isExpanded = m_expandedGroupKeys.contains(group.groupKey);
      m_items.push_back(
          NotificationDisplayItem{
              .kind =
                  isExpanded ? NotificationDisplayItemKind::GroupHeader : NotificationDisplayItemKind::CollapsedGroup,
              .notificationId = group.entryIds.front(),
              .groupKey = group.groupKey,
              .appName = group.appName,
              .totalCount = group.entryIds.size(),
          }
      );
      if (isExpanded) {
        for (const uint32_t id : group.entryIds) {
          m_items.push_back({.kind = NotificationDisplayItemKind::GroupChild, .notificationId = id});
        }
      }
    }
  }

  m_stale = false;
  m_serial = serial;
  m_relativeTimeSlot = relativeTimeSlot;
  m_groupByApp = groupByApp;
  return true;
}

bool NotificationHistoryModel::dropVanished() {
  return std::erase_if(
             m_items,
             [this](const NotificationDisplayItem& item) {
               return m_notifications.findHistoryEntry(item.notificationId) == nullptr;
             }
         )
      > 0;
}

void NotificationHistoryModel::reset() {
  m_items.clear();
  m_expandedIds.clear();
  m_expandedGroupKeys.clear();
  m_stale = true;
}

std::optional<std::size_t> NotificationHistoryModel::indexOf(uint32_t id) const {
  for (std::size_t i = 0; i < m_items.size(); ++i) {
    if (m_items[i].notificationId == id) {
      return i;
    }
  }
  return std::nullopt;
}

void NotificationHistoryModel::setFilter(NotificationHistoryFilter filter) {
  m_filter = filter;
  m_stale = true;
}

void NotificationHistoryModel::toggleExpanded(uint32_t id) {
  if (m_expandedIds.erase(id) == 0) {
    m_expandedIds.insert(id);
  }
}

void NotificationHistoryModel::toggleGroup(const std::string& key) {
  if (m_expandedGroupKeys.erase(key) == 0) {
    m_expandedGroupKeys.insert(key);
  }
  m_stale = true;
}

void NotificationHistoryModel::collapseGroup(const std::string& key) {
  m_expandedGroupKeys.erase(key);
  m_stale = true;
}

std::vector<uint32_t> NotificationHistoryModel::groupIds(const std::string& key, WallTimePoint now) const {
  std::vector<uint32_t> ids;
  for (const auto& entry : m_notifications.history()) {
    if (matchesFilter(entry, m_filter, now) && notificationGroupKey(entry.notification) == key) {
      ids.push_back(entry.notification.id);
    }
  }
  return ids;
}
