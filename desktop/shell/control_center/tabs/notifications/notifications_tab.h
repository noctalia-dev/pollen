#pragma once

#include "icons/icon_resolver.h"
#include "render/animation/animation_manager.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/notifications/history_model.h"
#include "ui/palette.h"
#include "ui/signal.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class NotificationManager;
class ConfigService;
class WaylandConnection;
class Button;
class Segmented;
class VirtualListView;
class Label;
class NotificationHistoryAdapter;

class NotificationsTab : public Tab {
public:
  NotificationsTab(NotificationManager& notifications, WaylandConnection& wayland, ConfigService& config);
  ~NotificationsTab() override;

  std::unique_ptr<Flex> create() override;
  const ScrollView* sizingScroll() const noexcept override;
  std::unique_ptr<Flex> createHeaderActions() override;
  void onClose() override;
  bool handleKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit) override;

private:
  struct PendingRemoval {
    NotificationDisplayItem item;
    std::vector<uint32_t> ids;
  };

  void onPanelCardOpacityChanged(float opacity) override;
  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  std::optional<ColorSpec> iconTint() const;
  void clearAllNotifications();
  void finishClearAll(bool refreshPanel);
  void removeNotificationEntry(uint32_t id);
  void removeGroupEntries(const std::string& key);
  void requestItemRemoval(const NotificationDisplayItem& item);
  [[nodiscard]] std::vector<uint32_t> removalIdsFor(const NotificationDisplayItem& item) const;
  void applyRemoval(const PendingRemoval& removal);
  void commitRemovals(const std::vector<PendingRemoval>& removals, bool refreshPanel);
  std::vector<PendingRemoval> takePendingRemovals();
  void finishPendingRemovals(bool refreshPanel);
  void onRowExitFinished(std::uint64_t key);
  void toggleDoNotDisturb();
  void toggleNotificationExpanded(uint32_t id);
  void toggleGroupExpanded(const std::string& key);
  // Dismisses the notification if it is still live and drops it from the history.
  void discard(uint32_t id);
  void invokeNotificationAction(uint32_t id, const std::string& actionKey);
  bool refreshDataSnapshot();
  void syncDndButton();
  void updateEmptyState(bool hasFiltered);

  void dropVanishedFiltered();

  NotificationManager& m_notifications;
  ConfigService& m_config;
  Signal<>::ScopedConnection m_appIconColorizeConn;
  WaylandConnection& m_wayland;
  IconResolver m_iconResolver;
  NotificationHistoryModel m_model;
  std::unique_ptr<NotificationHistoryAdapter> m_adapter;
  Flex* m_root = nullptr;
  VirtualListView* m_list = nullptr;
  Flex* m_emptyCard = nullptr;
  Label* m_emptyTitle = nullptr;
  Button* m_clearAllButton = nullptr;
  Button* m_dndButton = nullptr;
  Segmented* m_filter = nullptr;
  AnimationManager::Id m_fade = 0;
  AnimationManager::Id m_clearAllAnim = 0;
  std::unordered_map<std::uint64_t, PendingRemoval> m_pendingRemovals;
  std::unordered_set<std::uint64_t> m_activeExits;
  std::vector<uint32_t> m_clearAllActiveIds;
  std::vector<uint32_t> m_clearAllHistoryIds;
  bool m_clearingAll = false;
};
