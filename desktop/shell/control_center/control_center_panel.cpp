#include "shell/control_center/control_center_panel.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/input/keybind_matcher.h"
#include "dbus/mpris/mpris_service.h"
#include "i18n/i18n.h"
#include "notification/notification_manager.h"
#include "render/animation/motion_service.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "shell/bar/widget_gesture.h"
#include "shell/panel/panel_manager.h"
#include "shell/wallpaper/panel/wallpaper_panel.h"
#include "system/dependency_service.h"
#include "system/easyeffects_service.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "ui/split_pane_focus.h"
#include "ui/style.h"
#include "umbriel/compositor_platform.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>

using namespace control_center;

namespace {

  constexpr auto kMprisRefreshMinInterval = std::chrono::milliseconds(750);
} // namespace

ControlCenterPanel::ControlCenterPanel(const ControlCenterServices& services) {
  m_hasPowerServices = services.upower != nullptr || services.powerProfiles != nullptr;
  WaylandConnection* wayland = services.platform != nullptr ? &services.platform->wayland() : nullptr;
  m_config = services.config;
  m_mpris = services.mpris;
  m_notificationManager = services.notifications;
  m_dependencies = services.dependencies;
  m_tabs[tabIndex(TabId::Home)] = std::make_unique<HomeTab>(services, [this](std::string_view key) -> std::string_view {
    const auto* const tab = std::ranges::find(kTabs, key, &TabMeta::key);
    return tab != kTabs.end() && isTabVisible(tab->id) ? tab->titleKey : "";
  });
  m_tabs[tabIndex(TabId::Wallpaper)] = std::make_unique<WallpaperPicker>(
      wayland, services.config, services.thumbnails, services.wallpaperScanner, services.theme
  );
  m_tabs[tabIndex(TabId::Media)] = std::make_unique<MediaTab>(
      services.mpris, services.httpClient, services.spectrum, services.config, wayland,
      PanelManager::instance().renderContext()
  );
  m_tabs[tabIndex(TabId::Audio)] = std::make_unique<AudioTab>(
      services.audio, services.easyEffects, services.mpris, services.config, wayland,
      PanelManager::instance().renderContext()
  );
  m_tabs[tabIndex(TabId::Weather)] = std::make_unique<WeatherTab>(services.weather, services.config);
  m_tabs[tabIndex(TabId::Calendar)] =
      std::make_unique<CalendarTab>(services.config, services.calendar, services.platform);
  m_tabs[tabIndex(TabId::Notifications)] =
      std::make_unique<NotificationsTab>(services.notifications, services.platform, services.config);
  m_tabs[tabIndex(TabId::Network)] =
      std::make_unique<NetworkTab>(services.network, services.networkSecrets, services.externalIp, services.modem);
  m_tabs[tabIndex(TabId::Bluetooth)] = std::make_unique<BluetoothTab>(services.bluetooth, services.bluetoothAgent);
  m_tabs[tabIndex(TabId::Monitor)] = std::make_unique<MonitorTab>(services.brightness, services.config);
  m_tabs[tabIndex(TabId::System)] = std::make_unique<SystemTab>(services.sysmon);
  m_tabs[tabIndex(TabId::Power)] = std::make_unique<PowerTab>(services.upower, services.powerProfiles);
}

LayoutSize ControlCenterPanel::viewSize(TabId tab) const {
  constexpr float row = Style::controlHeightLg;
  constexpr float wide = kBaseWidth + 10 * Style::fontSizeBody;
  const auto size = [this](float width, float height) { return LayoutSize{scaled(width), scaled(height)}; };
  switch (tab) {
  case TabId::Home:
    return size(kBaseWidth, 10 * row);
  case TabId::Wallpaper:
    return size(kBaseWidth + WallpaperPicker::kExtraWidth, WallpaperPicker::kMaxHeight);
  case TabId::Calendar:
    return size(wide, 11.5F * row);
  case TabId::Weather:
    return static_cast<const WeatherTab&>(*m_tabs[tabIndex(tab)]).hasConditions() ? size(wide, 13 * row)
                                                                                  : size(kBaseWidth, 9 * row);
  case TabId::System:
    return size(wide, 13 * row);
  case TabId::Notifications:
    return size(kBaseWidth, 11.5F * row);
  case TabId::Media:
    return size(kBaseWidth - 2 * row, 9 * row);
  default:
    return size(kBaseWidth, 12 * row);
  }
}

float ControlCenterPanel::preferredWidth() const {
  return std::ranges::max(kTabs | std::views::transform([this](auto tab) { return viewSize(tab.id).width; }));
}

float ControlCenterPanel::preferredHeight() const {
  return std::ranges::max(kTabs | std::views::transform([this](auto tab) { return viewSize(tab.id).height; }));
}

std::optional<LayoutSize> ControlCenterPanel::fittedCardSize() const { return viewSize(m_activeTab); }

bool ControlCenterPanel::fitsContentHeight() const noexcept {
  return m_body && m_tabs[tabIndex(m_activeTab)]->sizingScroll();
}

float ControlCenterPanel::measureContentHeight(Renderer&, float) {
  const auto& view = *m_tabs[tabIndex(m_activeTab)];
  const auto* scroll = view.sizingScroll();
  const float minimum = scaled(
      kMinPanelHeight - 2 * Style::panelPadding - (m_activeTab == TabId::Notifications ? Style::controlHeightLg : 0.0F)
  );
  // A virtual list may be hidden behind its empty state. Ignore the previous list's cached rows.
  for (const Node* node = scroll; node && node != m_body; node = node->parent()) {
    if (!node->visible()) {
      return minimum;
    }
  }
  const float fixed = m_rootLayout->height() - scroll->contentViewportHeight();
  return std::max(minimum, fixed + view.scrollContentHeight());
}

PanelPlacement ControlCenterPanel::panelPlacement() const noexcept {
  return m_config == nullptr ? PanelPlacement::Attached : m_config->config().shell.panel.controlCenterPlacement;
}

bool ControlCenterPanel::dismissTransientUi() {
  const std::size_t activeIdx = tabIndex(m_activeTab);
  return m_tabs[activeIdx] != nullptr && m_tabs[activeIdx]->dismissTransientUi();
}

void ControlCenterPanel::create() {
  const float scale = contentScale();
  auto rootLayout = ui::row({
      .out = &m_rootLayout,
      .align = FlexAlign::Stretch,
      .gap = Style::panelPadding * scale,
      .padding = 0.0F,
  });

  setRoot(std::move(rootLayout));

  if (m_animations != nullptr) {
    root()->setAnimationManager(m_animations);
  }

  if (m_dependencies != nullptr) {
    m_dependencies->rescan();
  }
}

void ControlCenterPanel::createContent() {
  const float scale = contentScale();
  auto content = ui::column({
      .out = &m_content,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
      .clipChildren = true,
      .flexGrow = 4.0F,
  });

  auto dismissArea = ui::inputArea({});
  dismissArea->setParticipatesInLayout(false);
  dismissArea->setZIndex(-1);
  dismissArea->setFocusable(false);
  dismissArea->setTabStop(false);
  dismissArea->setOnPress([this](const InputArea::PointerData&) {
    const std::size_t activeIdx = tabIndex(m_activeTab);
    if (m_tabs[activeIdx] != nullptr && m_tabs[activeIdx]->dismissTransientUi()) {
      PanelManager::instance().refresh();
    }
  });
  m_contentDismissArea = static_cast<InputArea*>(content->addChild(std::move(dismissArea)));

  if (m_activeTab != TabId::Home) {
    const auto* const meta = std::ranges::find(kTabs, m_activeTab, &TabMeta::id);
    auto header = ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
        ui::button({
            .glyph = Style::rtl() ? "arrow-right" : "arrow-left",
            .glyphSize = Style::fontSizeHeader * scale,
            .variant = ButtonVariant::Ghost,
            .tooltip = i18n::tr("control-center.back"),
            .onClick = [this] { navigateHistory(-1); },
        }),
        ui::label({
            .text = i18n::tr(m_activeTab == TabId::Media ? "control-center.media.now-playing" : meta->titleKey),
            .fontSize = Style::fontSizeHeader * scale,
            .fontWeight = FontWeight::Bold,
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .maxLines = 1,
            .flexGrow = 1.0F,
        })
    );
    if (auto actions = m_tabs[tabIndex(m_activeTab)]->createHeaderActions()) {
      header->addChild(std::move(actions));
    }
    content->addChild(std::move(header));
    content->addChild(ui::separator({}));
  }

  auto bodies = ui::column({
      .out = &m_tabBodies,
      .align = FlexAlign::Stretch,
      .gap = 0.0F,
      .clipChildren = true,
      .flexGrow = 1.0F,
  });

  content->addChild(std::move(bodies));
  m_rootLayout->addChild(std::move(content));
}

void ControlCenterPanel::onPanelCardOpacityChanged(float opacity) {
  if (m_body) {
    m_tabs[tabIndex(m_activeTab)]->setPanelCardOpacity(opacity);
  }
}

void ControlCenterPanel::doLayout(Renderer& renderer, float width, float height) {
  if (m_rootLayout == nullptr || m_content == nullptr || m_tabBodies == nullptr) {
    return;
  }

  m_rootLayout->setSize(width, height);
  m_rootLayout->layout(renderer);

  const float bodyWidth = m_tabBodies->width();
  const float bodyHeight = m_tabBodies->height();
  // Leave room for antialiasing before the tab viewport clips round corners.
  const float bodyContentHeight = std::max(1.0F, bodyHeight - scaled(Style::borderWidth));

  if (m_contentDismissArea != nullptr) {
    m_contentDismissArea->setPosition(0.0F, 0.0F);
    m_contentDismissArea->setFrameSize(m_content->width(), m_content->height());
  }

  if (m_body) {
    m_body->setSize(bodyWidth, bodyContentHeight);
    m_tabs[tabIndex(m_activeTab)]->layout(renderer, bodyWidth, bodyContentHeight);
  }
}

void ControlCenterPanel::doUpdate(Renderer& renderer) {
  // Navigation can originate in a button inside the outgoing view. Swap its
  // subtree here, after dispatch and with the panel render context current.
  if (!isTabFeatureAvailable(m_requestedTab)
      || (m_requestedTab == m_activeTab && m_body && !m_activeTabForced && !isTabVisible(m_activeTab))) {
    m_requestedTab = firstVisibleTab();
  }
  if (m_transition && m_transition->phase == ViewTransition::Phase::Finished) {
    finishTransition();
  }
  if (!m_body || m_activeTab != m_requestedTab) {
    loadTab(m_requestedTab);
  }
  m_tabs[tabIndex(m_activeTab)]->update(renderer);
}

void ControlCenterPanel::onFrameTick(float deltaMs, Renderer& renderer) {
  if (m_body) {
    m_tabs[tabIndex(m_activeTab)]->onFrameTick(deltaMs, renderer);
  }
}

void ControlCenterPanel::onOpen(std::string_view context) { m_requestedTab = tabFromContext(context); }

bool ControlCenterPanel::isContextActive(std::string_view context) const {
  return m_requestedTab == tabFromContext(context);
}

bool ControlCenterPanel::handleGlobalButton(std::uint32_t button, bool pressed) {
  using pollen::desktop::bar::Gesture;
  const auto gesture = pollen::desktop::bar::gestureForButton(button);
  if (gesture != Gesture::Back && gesture != Gesture::Forward) {
    return false;
  }
  if (pressed && !PanelManager::instance().inputDispatcher().pointerCaptured()) {
    navigateHistory(gesture == Gesture::Back ? -1 : 1);
  }
  // Resizing can leave the pointer outside. Consume both edges even at the ends of history.
  return true;
}

bool ControlCenterPanel::handleGlobalKey(
    std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit, bool /*repeat*/
) {
  if (pressed && !preedit) {
    if (KeybindMatcher::matches(KeybindAction::CategoryPrevious, sym, modifiers)) {
      cycleVisibleTabs(-1);
      return true;
    }
    if (KeybindMatcher::matches(KeybindAction::CategoryNext, sym, modifiers)) {
      cycleVisibleTabs(1);
      return true;
    }
  }
  auto& tab = m_tabs[tabIndex(m_activeTab)];
  return tab != nullptr && tab->handleKey(sym, modifiers, pressed, preedit);
}

void ControlCenterPanel::onClose() {
  finishTransition();
  if (m_body) {
    auto& view = *m_tabs[tabIndex(m_activeTab)];
    view.setActive(false);
    view.onClose();
    m_body = nullptr;
  }
  m_activeTab = m_requestedTab = TabId::Home;
  m_history.resize(1);
  m_historyIndex = 0;
  m_rootLayout = nullptr;
  m_content = nullptr;
  m_contentDismissArea = nullptr;
  m_tabBodies = nullptr;
  clearReleasedRoot();
}

bool ControlCenterPanel::deferExternalRefresh() const {
  if (!m_body || m_requestedTab != m_activeTab) {
    return false;
  }
  if (m_activeTab == TabId::Home) {
    return static_cast<const HomeTab*>(m_tabs[tabIndex(TabId::Home)].get())->dragging();
  }
  if (m_activeTab != TabId::Audio) {
    return false;
  }
  const auto* audioTab = dynamic_cast<const AudioTab*>(m_tabs[tabIndex(TabId::Audio)].get());
  return audioTab != nullptr && audioTab->dragging();
}

bool ControlCenterPanel::deferPointerRelayout() const { return deferExternalRefresh(); }

bool ControlCenterPanel::isTabFeatureAvailable(TabId tab) const {
  if (m_config == nullptr) {
    switch (tab) {
    case TabId::Power:
      return m_hasPowerServices;
    default:
      return true;
    }
  }
  const auto& cfg = m_config->config();
  switch (tab) {
  case TabId::Weather:
    return cfg.weather.enabled;
  case TabId::System:
    return cfg.system.monitor.enabled;
  case TabId::Power:
    return m_hasPowerServices;
  default:
    return true;
  }
}

bool ControlCenterPanel::isTabVisible(TabId tab) const {
  if (!isTabFeatureAvailable(tab)) {
    return false;
  }
  // Home is always shown so the panel never opens to an empty surface.
  if (tab == TabId::Home || m_config == nullptr) {
    return true;
  }
  const auto& hidden = m_config->config().controlCenter.hiddenTabs;
  return !std::ranges::contains(hidden, tabKey(tab));
}

bool ControlCenterPanel::isTabShown(TabId tab) const {
  if (tab == m_activeTab && m_activeTabForced) {
    return isTabFeatureAvailable(tab);
  }
  return isTabVisible(tab);
}

std::vector<ControlCenterPanel::TabCatalogEntry> ControlCenterPanel::hideableTabCatalog() {
  std::vector<TabCatalogEntry> out;
  out.reserve(kTabCount - 1);
  for (const auto& meta : kTabs) {
    if (meta.id == TabId::Home) {
      continue;
    }
    out.push_back({.key = meta.key, .titleKey = meta.titleKey});
  }
  return out;
}

std::vector<ControlCenterPanel::LauncherTabEntry> ControlCenterPanel::visibleTabsForLauncher() const {
  std::vector<LauncherTabEntry> out;
  out.reserve(kTabCount - 1);
  for (const auto& meta : kTabs) {
    // The launcher already lists the standalone wallpaper picker.
    if (meta.id == TabId::Home || meta.id == TabId::Wallpaper || !isTabVisible(meta.id)) {
      continue;
    }
    out.push_back({.key = meta.key, .titleKey = meta.titleKey, .glyph = meta.glyph});
  }
  return out;
}

std::string_view ControlCenterPanel::tabKey(TabId tab) {
  for (const auto& meta : kTabs) {
    if (meta.id == tab) {
      return meta.key;
    }
  }
  return {};
}

ControlCenterPanel::TabId ControlCenterPanel::firstVisibleTab() const {
  for (const auto& meta : kTabs) {
    if (isTabVisible(meta.id)) {
      return meta.id;
    }
  }
  return TabId::Home;
}

int ControlCenterPanel::visibleTabOrdinal(TabId tab) const {
  int ordinal = 0;
  for (const auto& meta : kTabs) {
    if (!isTabShown(meta.id)) {
      continue;
    }
    if (meta.id == tab) {
      return ordinal;
    }
    ++ordinal;
  }
  return 0;
}

void ControlCenterPanel::selectAdjacentVisibleTab(int direction) {
  if (direction == 0) {
    return;
  }

  const int activeOrdinal = visibleTabOrdinal(m_activeTab);
  const int targetOrdinal = activeOrdinal + direction;

  int ordinal = 0;
  for (const auto& meta : kTabs) {
    if (!isTabShown(meta.id)) {
      continue;
    }
    if (ordinal == targetOrdinal) {
      if (meta.id != m_activeTab) {
        m_requestedTab = meta.id;
        PanelManager::instance().refresh();
      }
      return;
    }
    ++ordinal;
  }
}

void ControlCenterPanel::cycleVisibleTabs(int direction) {
  int visibleCount = 0;
  for (const auto& meta : kTabs) {
    if (isTabShown(meta.id)) {
      ++visibleCount;
    }
  }
  if (direction == 0 || visibleCount <= 1) {
    return;
  }

  const int activeOrdinal = visibleTabOrdinal(m_activeTab);
  int targetOrdinal = (activeOrdinal + direction) % visibleCount;
  if (targetOrdinal < 0) {
    targetOrdinal += visibleCount;
  }
  selectAdjacentVisibleTab(targetOrdinal - activeOrdinal);
}

void ControlCenterPanel::finishTransition() {
  if (!m_transition) {
    return;
  }
  auto* outgoing = &m_transition->outgoing;
  if (m_animations) {
    m_animations->cancelForOwner(outgoing);
  }
  m_tabs[tabIndex(m_previousTab)]->onClose();
  m_transition.reset();
  m_rootLayout->removeChild(outgoing);
}

void ControlCenterPanel::navigateHistory(int direction) {
  for (auto i = static_cast<std::ptrdiff_t>(m_historyIndex) + direction; i >= 0 && i < std::ssize(m_history);
       i += direction) {
    const auto index = static_cast<std::size_t>(i);
    const auto tab = m_history[index];
    if (tab != m_requestedTab && isTabFeatureAvailable(tab)) {
      m_historyIndex = index;
      m_requestedTab = tab;
      PanelManager::instance().refresh();
      return;
    }
  }
}

void ControlCenterPanel::loadTab(TabId tab) {
  // Going back or forward already moved the cursor. Only a new visit replaces the forward history.
  if (m_history[m_historyIndex] != tab) {
    m_history.resize(m_historyIndex + 1);
    m_history.push_back(tab);
    ++m_historyIndex;
  }
  finishTransition();
  auto* outgoing = m_content;
  if (m_body) {
    auto& input = PanelManager::instance().inputDispatcher();
    // Keep the outgoing button highlighted until it fades out.
    if (auto* area = input.hoveredArea(); isNodeInSubtree(area, m_content)) {
      if (auto* button = dynamic_cast<Button*>(area->parent())) {
        button->setHoveredVisual(true);
      }
    }
    input.setFocus(nullptr);
    m_tabs[tabIndex(m_activeTab)]->setActive(false);
    m_previousTab = m_activeTab;
    outgoing->setParticipatesInLayout(false);
    outgoing->setHitTestVisible(false);
    outgoing->setExcludeSubtreeFromTabOrder(true);
  }

  m_activeTab = tab;
  m_activeTabForced = !isTabVisible(tab);
  if (tab == TabId::Notifications && m_notificationManager) {
    m_notificationManager->markNotificationHistorySeen();
  }
  auto& view = *m_tabs[tabIndex(tab)];
  view.setContentScale(contentScale());
  view.setPanelCardOpacity(panelCardOpacity());
  createContent();
  if (outgoing) {
    m_transition.emplace(*outgoing, *m_content);
    if (m_animations && MotionService::instance().enabled()) {
      m_content->setOpacity(0.0F);
      m_content->setHitTestVisible(false);
      m_content->setExcludeSubtreeFromTabOrder(true);
    } else {
      finishTransition();
    }
  }
  auto body = view.create();
  body->setParticipatesInLayout(false);
  m_body = body.get();
  m_tabBodies->addChild(std::move(body));
  view.setActive(true);
  scheduleMprisRefreshFor(tab);
}

void ControlCenterPanel::scheduleMprisRefreshFor(TabId tab) {
  if (m_mpris == nullptr || m_mprisRefreshScheduled || (tab != TabId::Home && tab != TabId::Media)) {
    return;
  }

  const auto now = std::chrono::steady_clock::now();
  if (m_lastMprisRefreshAt.time_since_epoch().count() != 0 && now - m_lastMprisRefreshAt < kMprisRefreshMinInterval) {
    return;
  }

  m_lastMprisRefreshAt = now;
  m_mprisRefreshScheduled = true;
  DeferredCall::callLater([this] {
    m_mprisRefreshScheduled = false;
    if (m_mpris == nullptr || !PanelManager::instance().isOpenPanel("control-center")) {
      return;
    }
    m_mpris->refreshPlayers();
    PanelManager::instance().requestUpdateOnly();
    PanelManager::instance().requestRedraw();
  });
}

ControlCenterPanel::TabId ControlCenterPanel::tabFromContext(std::string_view context) const {
  for (const auto& tab : kTabs) {
    if (context == tab.key) {
      return tab.id;
    }
  }
  return TabId::Home;
}

std::size_t ControlCenterPanel::tabIndex(TabId id) { return static_cast<std::size_t>(id); }

void ControlCenterPanel::scrollFocusedInputIntoView(InputArea* area) {
  // Pointer focus precedes hit testing within a grid. Scrolling here would move the tile under the click.
  if (!area || !InputDispatcher::keyboardModality()) {
    return;
  }

  if (auto* scrollView = findEnclosingScrollView(area);
      scrollView && area->height() < scrollView->contentViewportHeight()) {
    scrollNodeIntoScrollView(*scrollView, nullptr, *area, Style::spaceMd * contentScale());
    PanelManager::instance().requestLayout();
  }
}
