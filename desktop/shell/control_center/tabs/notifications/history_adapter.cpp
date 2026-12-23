#include "shell/control_center/tabs/notifications/history_adapter.h"

#include "notification/notification_manager.h"
#include "shell/control_center/tabs/notifications/history_model.h"
#include "shell/control_center/tabs/notifications/history_row.h"
#include "ui/style.h"

#include <utility>

NotificationHistoryAdapter::NotificationHistoryAdapter(
    const NotificationHistoryModel& model, const NotificationManager& notifications, IconResolver& iconResolver,
    Callbacks callbacks, float scale, float fillOpacity, std::optional<ColorSpec> iconTint
)
    : m_model(model), m_notifications(notifications), m_iconResolver(iconResolver), m_callbacks(std::move(callbacks)),
      m_scale(scale), m_fillOpacity(fillOpacity), m_iconTint(iconTint) {}

bool NotificationHistoryAdapter::setIconTint(std::optional<ColorSpec> tint) {
  if (tint == m_iconTint) {
    return false;
  }
  m_iconTint = tint;
  return true;
}

std::size_t NotificationHistoryAdapter::itemCount() const { return m_model.items().size(); }

std::uint64_t NotificationHistoryAdapter::itemKey(std::size_t index) const {
  const auto& item = m_model.items()[index];
  if (item.kind == NotificationDisplayItemKind::CollapsedGroup) {
    return static_cast<std::uint64_t>(item.notificationId) | (1ULL << 32);
  }
  if (item.kind == NotificationDisplayItemKind::GroupHeader) {
    return std::hash<std::string>{}(item.groupKey) | (2ULL << 62);
  }
  return item.notificationId;
}

std::uint64_t NotificationHistoryAdapter::itemRevision(std::size_t index) const {
  const auto& item = m_model.items()[index];
  const auto* entry = m_notifications.findHistoryEntry(item.notificationId);
  if (entry == nullptr) {
    return 0;
  }
  std::uint64_t revision = entry->eventSerial;
  revision ^= static_cast<std::uint64_t>(m_model.relativeTimeSlot()) * 0x9E3779B185EBCA87ULL;
  if (m_model.isExpanded(item.notificationId)) {
    revision ^= 0xD1B54A32D192ED03ULL;
  }
  revision ^= static_cast<std::uint64_t>(Style::cornerRadiusScale() * 10000.0F) * 0xC2B2AE3D27D4EB4FULL;
  revision ^= (static_cast<std::uint64_t>(item.totalCount) << 16U);
  revision ^= (static_cast<std::uint64_t>(item.kind) << 48U);
  return revision;
}

float NotificationHistoryAdapter::measureItem(Renderer& renderer, std::size_t index, float width) {
  const auto& item = m_model.items()[index];
  const auto* entry = m_notifications.findHistoryEntry(item.notificationId);
  if (entry == nullptr) {
    return 1.0F;
  }
  return measureNotificationRow(
      renderer, item, *entry, m_scale, width, m_model.isExpanded(item.notificationId),
      m_notifications.hasPendingDBusClose(item.notificationId)
  );
}

std::unique_ptr<Node> NotificationHistoryAdapter::createItem() {
  return std::make_unique<NotificationHistoryRow>(m_scale, m_fillOpacity);
}

void NotificationHistoryAdapter::bindItem(
    Renderer& renderer, Node& item, std::size_t index, float width, ItemState /*state*/
) {
  auto& row = static_cast<NotificationHistoryRow&>(item);
  row.setFillOpacity(m_fillOpacity);

  const auto& displayItem = m_model.items()[index];
  const uint32_t id = displayItem.notificationId;
  const auto* entry = m_notifications.findHistoryEntry(id);
  if (entry == nullptr) {
    return;
  }
  std::function<void()> onToggle;
  std::function<void()> onRemove;

  if (displayItem.kind == NotificationDisplayItemKind::CollapsedGroup
      || displayItem.kind == NotificationDisplayItemKind::GroupHeader) {
    onToggle = [toggle = m_callbacks.toggleGroup, key = displayItem.groupKey] { toggle(key); };
    onRemove = [remove = m_callbacks.removeGroup, key = displayItem.groupKey] { remove(key); };
  } else {
    onToggle = [toggle = m_callbacks.toggleEntry, id] { toggle(id); };
    onRemove = [remove = m_callbacks.removeEntry, id] { remove(id); };
  }
  row.bind(
      renderer, displayItem, *entry, width, m_model.isExpanded(id), m_notifications.hasPendingDBusClose(id),
      m_iconResolver, m_iconTint, std::move(onToggle), std::move(onRemove), m_callbacks.invokeAction
  );
}
