#include "shell/control_center/tabs/notifications/notifications_tab.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "notification/notification_manager.h"
#include "render/core/renderer.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/control_center/tabs/notifications/history_adapter.h"
#include "shell/control_center/tabs/notifications/history_row.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/label.h"
#include "ui/controls/segmented.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace control_center;

namespace {

  constexpr Logger kLog("control-center-notifications");

} // namespace

NotificationsTab::NotificationsTab(
    NotificationManager& notifications, WaylandConnection& wayland, ConfigService& config
)
    : m_notifications(notifications), m_config(config), m_wayland(wayland), m_model(notifications) {
  m_appIconColorizeConn =
      shellAppIconColorizationChanged().connect([] { PanelManager::instance().requestUpdateOnly(); });
}

NotificationsTab::~NotificationsTab() = default;

const ScrollView* NotificationsTab::sizingScroll() const noexcept { return m_list ? &m_list->scrollView() : nullptr; }

std::unique_ptr<Flex> NotificationsTab::create() {
  const float scale = contentScale();
  auto tab = ui::column({
      .out = &m_root,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
  });

  tab->addChild(
      ui::segmented({
          .out = &m_filter,
          .options =
              std::vector<ui::SegmentedOption>{
                  {.label = i18n::tr("control-center.notifications.filter.all")},
                  {.label = i18n::tr("control-center.notifications.filter.today")},
                  {.label = i18n::tr("control-center.notifications.filter.yesterday")},
                  {.label = i18n::tr("control-center.notifications.filter.older")},
              },
          .selectedIndex = static_cast<std::size_t>(m_model.filter()),
          .fontSize = Style::fontSizeCaption,
          .scale = scale,
          .surfaceOpacity = panelCardOpacity(),
          .equalSegmentWidths = true,
          .onChange = [this](std::size_t idx) {
            if (m_clearingAll) {
              finishClearAll(true);
            }
            if (idx == static_cast<std::size_t>(m_model.filter())) {
              return;
            }

            // A filter switch commits exiting rows immediately so they cannot live under the wrong filter.
            finishPendingRemovals(true);
            m_model.setFilter(static_cast<NotificationHistoryFilter>(idx));
            m_list->scrollView().setScrollOffset(0.0F);
            PanelManager::instance().requestLayout();
            if (auto* animations = m_list->animationManager()) {
              if (m_fade != 0) {
                animations->cancel(m_fade);
              }
              auto fade = [list = m_list, empty = m_emptyCard](float opacity) {
                list->setOpacity(opacity);
                empty->setOpacity(opacity);
                PanelManager::instance().requestRedraw();
              };
              fade(0.4F);
              m_fade = animations->animate(0.4F, 1.0F, 140.0F, Easing::EaseOutCubic, fade, {}, m_list);
              PanelManager::instance().requestFrameTick();
            }
          },
      })
  );

  m_adapter = std::make_unique<NotificationHistoryAdapter>(
      m_model, m_notifications, m_iconResolver,
      NotificationHistoryAdapter::Callbacks{
          .toggleGroup = [this](const std::string& key) { toggleGroupExpanded(key); },
          .removeGroup = [this](const std::string& key) { removeGroupEntries(key); },
          .toggleEntry = [this](uint32_t id) { toggleNotificationExpanded(id); },
          .removeEntry = [this](uint32_t id) { removeNotificationEntry(id); },
          .invokeAction = [this](uint32_t id, const std::string& key) { invokeNotificationAction(id, key); },
      },
      scale, panelCardOpacity(), iconTint()
  );

  tab->addChild(
      ui::virtualListView({
          .out = &m_list,
          .contentScale = scale,
          .itemGap = Style::spaceMd * scale,
          .overscanItems = 3,
          .adapter = m_adapter.get(),
          .flexGrow = 1.0F,
          .configure = [](VirtualListView& list) {
            list.setFillWidth(true);
            list.setFillHeight(true);
          },
      })
  );

  tab->addChild(
      ui::column(
          {
              .out = &m_emptyCard,
              .align = FlexAlign::Center,
              .justify = FlexJustify::Center,
              .gap = Style::spaceXs * scale,
              .flexGrow = 1.0F,
              .visible = false,
          },
          ui::glyph({
              .glyph = "bell",
              .glyphSize = 1.5F * Style::baseGlyphSize * scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          }),
          ui::label({
              .out = &m_emptyTitle,
              .font = {.size = Style::fontSizeBody * scale},
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .textAlign = TextAlign::Center,
          })
      )
  );

  return tab;
}

std::unique_ptr<Flex> NotificationsTab::createHeaderActions() {
  const float scale = contentScale();
  const bool dndEnabled = m_notifications.doNotDisturb();
  return ui::row(
      {
          .align = FlexAlign::Center,
          .gap = Style::spaceSm * scale,
      },
      ui::button({
          .out = &m_clearAllButton,
          .text = i18n::tr("control-center.notifications.clear-all"),
          .variant = ButtonVariant::Ghost,
          .onClick = [this] { clearAllNotifications(); },
      }),
      ui::button({
          .out = &m_dndButton,
          .glyph = dndEnabled ? "bell-off" : "bell",
          .selected = dndEnabled,
          .tooltip =
              i18n::tr(dndEnabled ? "control-center.notifications.dnd-off" : "control-center.notifications.dnd-on"),
          .onClick = [this] { toggleDoNotDisturb(); },
          .configure = [scale](Button& button) { control_center::configureHeaderButton(button, scale); },
      })
  );
}

void NotificationsTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_root == nullptr || m_filter == nullptr) {
    return;
  }

  refreshDataSnapshot();
  m_root->setSize(contentWidth, bodyHeight);
  m_root->layout(renderer);
}

std::optional<ColorSpec> NotificationsTab::iconTint() const {
  const auto& config = m_config.config();
  return effectiveShellAppIconColorizationTint(config.shell, config.notification.colorizeIcons);
}

void NotificationsTab::doUpdate(Renderer& renderer) {
  if (m_clearingAll) {
    return;
  }
  if (m_adapter != nullptr && m_adapter->setIconTint(iconTint())) {
    m_list->notifyDataChanged();
  }
  if (refreshDataSnapshot() && m_root != nullptr) {
    m_root->layout(renderer);
  }
}

void NotificationsTab::onClose() {
  if (m_clearingAll) {
    finishClearAll(false);
  }
  finishPendingRemovals(false);
  if (m_fade != 0 && m_list != nullptr && m_list->animationManager() != nullptr) {
    m_list->animationManager()->cancel(m_fade);
  }
  m_fade = 0;
  if (m_list != nullptr) {
    m_list->setAdapter(nullptr);
  }
  m_root = nullptr;
  m_list = nullptr;
  m_emptyCard = nullptr;
  m_emptyTitle = nullptr;
  m_filter = nullptr;
  m_clearAllButton = nullptr;
  m_dndButton = nullptr;
  m_adapter.reset();
  m_model.reset();
}

void NotificationsTab::clearAllNotifications() {
  if (m_clearingAll) {
    return;
  }
  finishPendingRemovals(true);
  refreshDataSnapshot();
  m_clearingAll = true;
  if (m_clearAllButton != nullptr) {
    m_clearAllButton->setEnabled(false);
  }
  auto* animations = m_list != nullptr ? m_list->animationManager() : nullptr;
  if (animations == nullptr) {
    finishClearAll(true);
    return;
  }
  if (m_fade != 0) {
    animations->cancel(m_fade);
    m_fade = 0;
  }
  m_list->setHitTestVisible(false);
  const float distance = std::max(m_list->width(), 160.0F * contentScale());
  auto slide = [list = m_list, distance](float progress) {
    list->setTranslate(distance * progress, 0.0F);
    list->setOpacity(1.0F - progress);
    PanelManager::instance().requestRedraw();
  };
  m_clearAllAnim = animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animNormal), Easing::EaseInOutQuad, slide,
      [this] {
        m_clearAllAnim = 0;
        finishClearAll(true);
      },
      m_list
  );
  PanelManager::instance().requestFrameTick();
}

void NotificationsTab::finishClearAll(bool refreshPanel) {
  if (!m_clearingAll) {
    return;
  }
  if (m_clearAllAnim != 0 && m_list != nullptr && m_list->animationManager() != nullptr) {
    m_list->animationManager()->cancel(m_clearAllAnim);
  }
  m_clearAllAnim = 0;
  m_clearingAll = false;
  if (m_list != nullptr) {
    m_list->setTranslate(0.0F, 0.0F);
    m_list->setOpacity(1.0F);
    m_list->setHitTestVisible(true);
  }
  if (m_clearAllButton != nullptr) {
    m_clearAllButton->setEnabled(true);
  }

  std::vector<uint32_t> activeIds;
  activeIds.reserve(m_notifications.all().size());
  for (const auto& notification : m_notifications.all()) {
    activeIds.push_back(notification.id);
  }
  for (const uint32_t id : activeIds) {
    m_notifications.close(id, CloseReason::Dismissed);
  }
  m_notifications.clearHistory();
  m_model.reset();
  if (m_list != nullptr) {
    m_list->notifyDataChanged();
  }
  if (refreshPanel) {
    PanelManager::instance().refresh();
  }
}

void NotificationsTab::toggleDoNotDisturb() {
  m_notifications.toggleDoNotDisturb();
  syncDndButton();
  PanelManager::instance().refresh();
}

bool NotificationsTab::handleKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit) {
  if (!pressed || preedit || !KeybindMatcher::matches(KeybindAction::Delete, sym, modifiers)) {
    return false;
  }
  if (m_clearingAll) {
    return true;
  }
  dropVanishedFiltered();
  if (m_model.items().empty()) {
    return false;
  }
  for (const auto& item : m_model.items()) {
    const std::uint64_t key = NotificationHistoryAdapter::itemKeyFor(item);
    if (m_pendingRemovals.contains(key) || m_activeExits.contains(key)) {
      continue;
    }
    requestItemRemoval(item);
    return true;
  }
  return true;
}

void NotificationsTab::discard(uint32_t id) {
  if (const auto* entry = m_notifications.findHistoryEntry(id); entry != nullptr && entry->active) {
    m_notifications.close(id, CloseReason::Dismissed);
  }
  m_notifications.removeHistoryEntry(id);
  m_model.collapse(id);
}

void NotificationsTab::removeNotificationEntry(uint32_t id) {
  if (m_clearingAll) {
    return;
  }
  for (const auto& item : m_model.items()) {
    if (item.notificationId == id
        && (item.kind == NotificationDisplayItemKind::Single
            || item.kind == NotificationDisplayItemKind::GroupChild)) {
      requestItemRemoval(item);
      return;
    }
  }
  NotificationDisplayItem item;
  item.notificationId = id;
  commitRemovals({item}, true);
}

void NotificationsTab::removeGroupEntries(const std::string& key) {
  if (m_clearingAll) {
    return;
  }
  for (const auto& item : m_model.items()) {
    if (item.groupKey == key
        && (item.kind == NotificationDisplayItemKind::CollapsedGroup
            || item.kind == NotificationDisplayItemKind::GroupHeader)) {
      requestItemRemoval(item);
      return;
    }
  }
  NotificationDisplayItem item;
  item.kind = NotificationDisplayItemKind::CollapsedGroup;
  item.groupKey = key;
  commitRemovals({item}, true);
}

void NotificationsTab::requestItemRemoval(const NotificationDisplayItem& item) {
  const std::uint64_t key = NotificationHistoryAdapter::itemKeyFor(item);
  if (m_pendingRemovals.contains(key) || m_activeExits.contains(key)) {
    return;
  }
  NotificationHistoryRow* row = m_adapter != nullptr ? m_adapter->boundRow(key) : nullptr;
  if (row == nullptr || row->isExiting()) {
    commitRemovals({item}, true);
    return;
  }
  m_pendingRemovals.emplace(key, item);
  m_activeExits.insert(key);
  row->startExit(key, [this, key] { onRowExitFinished(key); });
  PanelManager::instance().requestFrameTick();
}

void NotificationsTab::applyRemoval(const NotificationDisplayItem& item) {
  if (item.kind == NotificationDisplayItemKind::CollapsedGroup
      || item.kind == NotificationDisplayItemKind::GroupHeader) {
    for (const uint32_t id : m_model.groupIds(item.groupKey, WallClock::now())) {
      discard(id);
    }
    m_model.collapseGroup(item.groupKey);
    return;
  }
  discard(item.notificationId);
}

void NotificationsTab::commitRemovals(std::vector<NotificationDisplayItem> items, bool refreshPanel) {
  if (items.empty()) {
    return;
  }
  for (const auto& item : items) {
    if (m_adapter != nullptr) {
      m_adapter->resetExit(NotificationHistoryAdapter::itemKeyFor(item));
    }
    applyRemoval(item);
  }
  m_model.invalidate();
  if (m_list != nullptr) {
    m_list->notifyDataChanged();
  }
  if (refreshPanel) {
    PanelManager::instance().refresh();
  }
}

std::vector<NotificationDisplayItem> NotificationsTab::takePendingRemovals() {
  std::vector<NotificationDisplayItem> items;
  items.reserve(m_pendingRemovals.size());
  for (auto& entry : m_pendingRemovals) {
    items.push_back(std::move(entry.second));
  }
  m_pendingRemovals.clear();
  return items;
}

void NotificationsTab::finishPendingRemovals(bool refreshPanel) {
  if (m_adapter != nullptr) {
    m_adapter->resetExits();
  }
  if (m_pendingRemovals.empty()) {
    m_activeExits.clear();
    return;
  }
  m_activeExits.clear();
  commitRemovals(takePendingRemovals(), refreshPanel);
}

void NotificationsTab::onRowExitFinished(std::uint64_t key) {
  DeferredCall::callLater([this, key] {
    if (m_activeExits.erase(key) == 0) {
      return;
    }
    if (!m_activeExits.empty()) {
      return;
    }
    // Rapid removals commit together once the last exit finishes, so the list settles once.
    commitRemovals(takePendingRemovals(), true);
  });
}

void NotificationsTab::toggleNotificationExpanded(uint32_t id) {
  m_model.toggleExpanded(id);

  if (m_list != nullptr) {
    if (const auto index = m_model.indexOf(id); index.has_value()) {
      m_list->notifyItemChanged(*index);
    } else {
      m_list->notifyDataChanged();
    }
  }
  PanelManager::instance().refresh();
}

void NotificationsTab::toggleGroupExpanded(const std::string& key) {
  m_model.toggleGroup(key);
  if (m_list != nullptr) {
    m_list->notifyDataChanged();
  }
  PanelManager::instance().refresh();
}

void NotificationsTab::invokeNotificationAction(uint32_t id, const std::string& actionKey) {
  if (!m_notifications.hasPendingDBusClose(id)) {
    return;
  }
  const std::string activationToken = m_wayland.requestActivationToken(m_wayland.lastPointerSurface());
  if (!m_notifications.invokeAction(id, actionKey, activationToken, true)) {
    kLog.warn("notification history: failed to invoke action '{}' for #{}", actionKey, id);
    return;
  }

  m_model.invalidate();
  if (m_list != nullptr) {
    if (const auto index = m_model.indexOf(id); index.has_value()) {
      m_list->notifyItemChanged(*index);
    } else {
      m_list->notifyDataChanged();
    }
  }
  PanelManager::instance().refresh();
}

bool NotificationsTab::refreshDataSnapshot() {
  if (m_clearingAll) {
    return false;
  }
  const bool hasHistory = !m_notifications.history().empty();
  if (m_clearAllButton != nullptr) {
    m_clearAllButton->setVisible(hasHistory);
  }
  syncDndButton();

  const bool changed = m_model.refresh(m_config.config().notification.groupByApp, WallClock::now());
  if (changed && m_list != nullptr) {
    updateEmptyState(!m_model.items().empty());
    const auto& counts = m_model.counts();
    for (std::size_t i = 0; i < counts.size(); ++i) {
      auto* button = m_filter->segmentButton(i);
      button->setBadge(std::to_string(counts[i]));
      button->setOpacity(counts[i] || i == m_filter->selectedIndex() ? 1.0F : 0.7F);
    }
    m_list->notifyDataChanged();
  }
  return changed;
}

void NotificationsTab::syncDndButton() {
  if (m_dndButton == nullptr) {
    return;
  }

  const bool enabled = m_notifications.doNotDisturb();
  m_dndButton->setSelected(enabled);
  m_dndButton->setGlyph(enabled ? "bell-off" : "bell");
  m_dndButton->setTooltip(
      i18n::tr(enabled ? "control-center.notifications.dnd-off" : "control-center.notifications.dnd-on")
  );
}

void NotificationsTab::updateEmptyState(bool hasFiltered) {
  m_list->setVisible(hasFiltered);
  m_emptyCard->setVisible(!hasFiltered);
  if (!hasFiltered) {
    static constexpr const char* titles[] = {
        "control-center.notifications.empty-title",
        "control-center.notifications.empty-today",
        "control-center.notifications.empty-yesterday",
        "control-center.notifications.empty-older",
    };
    m_emptyTitle->setText(i18n::tr(titles[static_cast<std::size_t>(m_model.filter())]));
  }
}

void NotificationsTab::dropVanishedFiltered() {
  if (m_model.dropVanished() && m_list != nullptr) {
    m_list->notifyDataChanged();
  }
}

void NotificationsTab::onPanelCardOpacityChanged(float opacity) {
  if (m_filter != nullptr) {
    m_filter->setSurfaceOpacity(opacity);
  }
  if (m_adapter != nullptr) {
    m_adapter->setFillOpacity(opacity);
  }
  if (m_list != nullptr && !m_clearingAll) {
    m_list->notifyDataChanged();
  }
}
