#pragma once

#include "notification/notification.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

class NotificationManager;

enum class NotificationDisplayItemKind : uint8_t {
  Single,         // single notification
  CollapsedGroup, // group bundle, shows latest + count badge
  GroupHeader,    // header bar for an expanded group
  GroupChild      // individual message under the expanded group
};

struct NotificationDisplayItem {
  NotificationDisplayItemKind kind = NotificationDisplayItemKind::Single;
  uint32_t notificationId = 0;
  // Set on the two group kinds only.
  std::string groupKey;
  std::string appName;
  std::size_t totalCount = 1;
};

// In the order of the filter control.
enum class NotificationHistoryFilter : uint8_t { All, Today, Yesterday, Older };

// The rows of the history list: newest first, filtered by day, grouped by app, with what the user expanded.
class NotificationHistoryModel {
public:
  explicit NotificationHistoryModel(const NotificationManager& notifications) : m_notifications(notifications) {}

  // Rebuilds the items if anything they depend on changed. Returns false when they are still current.
  bool refresh(bool groupByApp, WallTimePoint now);
  // Makes the next refresh() rebuild even if the history did not change.
  void invalidate() { m_stale = true; }
  // Only removes the items history no longer holds. Returns whether there were any.
  bool dropVanished();
  // Forgets the items and everything expanded. The filter stays.
  void reset();

  const std::vector<NotificationDisplayItem>& items() const noexcept { return m_items; }
  std::optional<std::size_t> indexOf(uint32_t id) const;
  // Coarse wall-clock slot of the last rebuild, so relative times (e.g. "2 min ago") refresh without churning every
  // frame.
  std::int64_t relativeTimeSlot() const noexcept { return m_relativeTimeSlot; }

  const auto& counts() const noexcept { return m_counts; }
  NotificationHistoryFilter filter() const noexcept { return m_filter; }
  void setFilter(NotificationHistoryFilter filter);

  bool isExpanded(uint32_t id) const { return m_expandedIds.contains(id); }
  void toggleExpanded(uint32_t id);
  void collapse(uint32_t id) { m_expandedIds.erase(id); }
  void toggleGroup(const std::string& key);
  void collapseGroup(const std::string& key);

  // The notifications of a group that pass the filter.
  std::vector<uint32_t> groupIds(const std::string& key, WallTimePoint now) const;

private:
  const NotificationManager& m_notifications;
  std::vector<NotificationDisplayItem> m_items;
  std::unordered_set<uint32_t> m_expandedIds;
  std::unordered_set<std::string> m_expandedGroupKeys;
  NotificationHistoryFilter m_filter = NotificationHistoryFilter::All;
  std::array<std::size_t, 4> m_counts{};

  bool m_stale = true;
  bool m_groupByApp = true;
  std::uint64_t m_serial = 0;
  std::int64_t m_relativeTimeSlot = -1;
};
