#pragma once

#include "icons/icon_resolver.h"
#include "render/animation/animation_manager.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/notifications/history_model.h"
#include "ui/palette.h"
#include "ui/signal.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>

class NotificationManager;
class ConfigService;
class CompositorPlatform;
class Button;
class Segmented;
class VirtualListView;
class Label;
class NotificationHistoryAdapter;

class NotificationsTab : public Tab {
public:
  NotificationsTab(NotificationManager& notifications, CompositorPlatform& platform, ConfigService& config);
  ~NotificationsTab() override;

  std::unique_ptr<Flex> create() override;
  const ScrollView* sizingScroll() const noexcept override;
  std::unique_ptr<Flex> createHeaderActions() override;
  void onClose() override;
  bool handleKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit) override;

private:
  void onPanelCardOpacityChanged(float opacity) override;
  friend class NotificationHistoryAdapter;

  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  void clearAllNotifications();
  void removeNotificationEntry(uint32_t id);
  void removeGroupEntries(const std::string& key);
  void toggleDoNotDisturb();
  void toggleNotificationExpanded(uint32_t id);
  void toggleGroupExpanded(const std::string& key);
  // Dismisses the notification if it is still live and drops it from the history.
  void discard(uint32_t id);
  void invokeNotificationAction(uint32_t id, const std::string& actionKey);
  bool refreshDataSnapshot();
  void syncDndButton();
  void updateEmptyState(bool hasHistory, bool hasFiltered);

  // The filter slide keeps its snapshot; this only removes ids history no longer holds.
  void dropVanishedFiltered();
  void cancelFilterSlide();
  void beginFilterSlideOut(std::size_t nextIndex);
  void beginFilterSlideIn();
  void applyFilterSlide(float progress, bool slidingIn);

  NotificationManager& m_notifications;
  ConfigService& m_config;
  Signal<>::ScopedConnection m_appIconColorizeConn;
  std::optional<ColorSpec> m_lastIconTint;
  CompositorPlatform& m_platform;
  IconResolver m_iconResolver;
  NotificationHistoryModel m_model;
  std::unique_ptr<NotificationHistoryAdapter> m_adapter;
  Flex* m_root = nullptr;
  VirtualListView* m_list = nullptr;
  Flex* m_emptyCard = nullptr;
  Label* m_emptyTitle = nullptr;
  Label* m_emptyBody = nullptr;
  Button* m_clearAllButton = nullptr;
  Button* m_dndButton = nullptr;
  Segmented* m_filter = nullptr;
  std::size_t m_pendingFilterIndex = std::numeric_limits<std::size_t>::max();
  bool m_startFilterSlideIn = false;
  int m_filterSlideDirection = 0;
  float m_filterSlideBaseX = 0.0F;
  float m_filterSlideBaseY = 0.0F;
  AnimationManager::Id m_filterSlideAnimId = 0;
};
