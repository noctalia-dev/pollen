#include "shell/control_center/tabs/notifications/notifications_tab.h"

#include "config/config_service.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "notification/notification_manager.h"
#include "render/core/renderer.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/control_center/tabs/notifications/history_adapter.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/flex.h"
#include "ui/controls/label.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "umbriel/compositor_platform.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace control_center;

namespace {

  constexpr Logger kLog("control-center-notifications");

} // namespace

NotificationsTab::NotificationsTab(
    NotificationManager& notifications, CompositorPlatform& platform, ConfigService& config
)
    : m_notifications(notifications), m_config(config), m_platform(platform), m_model(notifications) {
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
            if (idx == static_cast<std::size_t>(m_model.filter())) {
              // Clicked back before the slide applied the other filter.
              m_filterSlide.cancel();
              return;
            }

            const int direction = idx > static_cast<std::size_t>(m_model.filter()) ? 1 : -1;
            m_filterSlide.start(direction, [this, filter = static_cast<NotificationHistoryFilter>(idx)] {
              m_model.setFilter(filter);
              m_list->scrollView().setScrollOffset(0.0F);
              PanelManager::instance().requestLayout();
            });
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
  m_filterSlide.attach(*m_list);

  tab->addChild(
      ui::column(
          {
              .out = &m_emptyCard,
              .align = FlexAlign::Center,
              .gap = Style::spaceSm * scale,
              .visible = false,
              .configure =
                  [scale](Flex& empty) {
                    applySectionCardStyle(empty, scale);
                    empty.clearFill();
                    empty.setPadding(Style::spaceLg * scale, Style::spaceMd * scale);
                  },
          },
          ui::label({
              .out = &m_emptyTitle,
              .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::Bold},
              .color = colorSpecFromRole(ColorRole::OnSurface),
          }),
          ui::label({
              .out = &m_emptyBody,
              .font = {.size = Style::fontSizeBody * scale},
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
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

  if (m_filterSlide.active()) {
    dropVanishedFiltered();
  } else {
    refreshDataSnapshot();
  }
  m_root->setSize(contentWidth, bodyHeight);
  m_root->layout(renderer);
  m_filterSlide.onLayout();
}

std::optional<ColorSpec> NotificationsTab::iconTint() const {
  const auto& config = m_config.config();
  return effectiveShellAppIconColorizationTint(config.shell, config.notification.colorizeIcons);
}

void NotificationsTab::doUpdate(Renderer& renderer) {
  if (m_adapter != nullptr && m_adapter->setIconTint(iconTint())) {
    m_list->notifyDataChanged();
  }
  if (m_filterSlide.active()) {
    dropVanishedFiltered();
    return;
  }
  if (refreshDataSnapshot() && m_root != nullptr) {
    m_root->layout(renderer);
  }
}

void NotificationsTab::onClose() {
  m_filterSlide.detach();
  if (m_list != nullptr) {
    m_list->setAdapter(nullptr);
  }
  m_root = nullptr;
  m_list = nullptr;
  m_emptyCard = nullptr;
  m_emptyTitle = nullptr;
  m_emptyBody = nullptr;
  m_filter = nullptr;
  m_clearAllButton = nullptr;
  m_dndButton = nullptr;
  m_adapter.reset();
  m_model.reset();
}

void NotificationsTab::clearAllNotifications() {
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
  PanelManager::instance().refresh();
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
  dropVanishedFiltered();
  if (m_model.items().empty()) {
    return false;
  }
  const auto& top = m_model.items().front();
  if (top.kind == NotificationDisplayItemKind::CollapsedGroup || top.kind == NotificationDisplayItemKind::GroupHeader) {
    removeGroupEntries(top.groupKey);
  } else {
    removeNotificationEntry(top.notificationId);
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
  discard(id);
  m_model.invalidate();
  if (m_list != nullptr) {
    m_list->notifyDataChanged();
  }
  PanelManager::instance().refresh();
}

void NotificationsTab::removeGroupEntries(const std::string& key) {
  for (const uint32_t id : m_model.groupIds(key, WallClock::now())) {
    discard(id);
  }
  m_model.collapseGroup(key);

  if (m_list != nullptr) {
    m_list->notifyDataChanged();
  }
  PanelManager::instance().refresh();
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
  const std::string activationToken = m_platform.requestActivationToken(m_platform.lastPointerSurface());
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
  const bool hasHistory = !m_notifications.history().empty();
  if (m_clearAllButton != nullptr) {
    m_clearAllButton->setVisible(hasHistory);
  }
  syncDndButton();

  const bool changed = m_model.refresh(m_config.config().notification.groupByApp, WallClock::now());
  updateEmptyState(hasHistory, !m_model.items().empty());
  if (changed && m_list != nullptr) {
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

void NotificationsTab::updateEmptyState(bool hasHistory, bool hasFiltered) {
  if (m_list != nullptr) {
    m_list->setVisible(hasFiltered);
  }
  if (m_emptyCard != nullptr) {
    m_emptyCard->setVisible(!hasFiltered);
  }

  if (m_emptyTitle == nullptr || m_emptyBody == nullptr) {
    return;
  }

  if (hasHistory) {
    m_emptyTitle->setText(i18n::tr("control-center.notifications.filter-empty-title"));
    m_emptyBody->setText(i18n::tr("control-center.notifications.filter-empty-body"));
  } else {
    m_emptyTitle->setText(i18n::tr("control-center.notifications.empty-title"));
    m_emptyBody->setText(i18n::tr("control-center.notifications.empty-body"));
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
  if (m_list != nullptr) {
    m_list->notifyDataChanged();
  }
}
