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

  struct HistoryDays {
    std::tm today{};
    std::tm yesterday{};

    explicit HistoryDays(WallTimePoint now) {
      const auto time = WallClock::to_time_t(now);
      localtime_r(&time, &today);
      yesterday = today;
      yesterday.tm_hour = 12;
      yesterday.tm_isdst = -1;
      --yesterday.tm_mday;
      mktime(&yesterday);
    }

    NotificationHistoryFilter bucket(const NotificationHistoryEntry& entry) const {
      if (!entry.notification.receivedWallClock) {
        return NotificationHistoryFilter::All;
      }
      const auto time = WallClock::to_time_t(*entry.notification.receivedWallClock);
      std::tm day{};
      localtime_r(&time, &day);
      if (day.tm_year == today.tm_year && day.tm_yday == today.tm_yday) {
        return NotificationHistoryFilter::Today;
      }
      if (day.tm_year == yesterday.tm_year && day.tm_yday == yesterday.tm_yday) {
        return NotificationHistoryFilter::Yesterday;
      }
      return NotificationHistoryFilter::Older;
    }
  };

} // namespace

bool NotificationHistoryModel::refresh(bool groupByApp, WallTimePoint now) {
  const std::uint64_t serial = m_notifications.changeSerial();
  const std::int64_t relativeTimeSlot = relativeTimeSlotAt(now);
  if (!m_stale && serial == m_serial && relativeTimeSlot == m_relativeTimeSlot && groupByApp == m_groupByApp) {
    return false;
  }

  m_items.reserve(m_notifications.history().size());
  const HistoryDays days(now);
  m_counts.fill(0);
  m_counts[0] = m_notifications.history().size();
  const auto include = [&](const NotificationHistoryEntry& entry) {
    const auto bucket = days.bucket(entry);
    if (bucket != NotificationHistoryFilter::All) {
      ++m_counts[static_cast<std::size_t>(bucket)];
    }
    return m_filter == NotificationHistoryFilter::All || m_filter == bucket;
  };

  if (!groupByApp) {
    m_expandedGroupKeys.clear();
    m_items.clear();
    for (const auto& historyEntry : std::views::reverse(m_notifications.history())) {
      if (include(historyEntry)) {
        m_items.push_back({.notificationId = historyEntry.notification.id});
      }
    }
  } else {
    std::vector<NotificationGroup> groups;
    std::unordered_map<std::string, std::size_t> groupIndexMap;

    for (const auto& historyEntry : std::views::reverse(m_notifications.history())) {
      if (!include(historyEntry)) {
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
  const HistoryDays days(now);
  for (const auto& entry : m_notifications.history()) {
    if ((m_filter == NotificationHistoryFilter::All || days.bucket(entry) == m_filter)
        && notificationGroupKey(entry.notification) == key) {
      ids.push_back(entry.notification.id);
    }
  }
  return ids;
}
