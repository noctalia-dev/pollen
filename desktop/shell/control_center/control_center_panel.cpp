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
#include "shell/control_center/tabs/screen_time_tab.h"
#include "shell/panel/panel_manager.h"
#include "shell/wallpaper/panel/wallpaper_panel.h"
#include "system/dependency_service.h"
#include "system/easyeffects_service.h"
#include "system/screen_time_service.h"
#include "ui/builders.h"
#include "ui/controls/roving_list_nav.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "ui/split_pane_focus.h"
#include "ui/style.h"
#include "umbriel/compositor_platform.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <wayland-client-protocol.h>

using namespace control_center;

namespace {

  constexpr auto kMprisRefreshMinInterval = std::chrono::milliseconds(750);
  // Full-height cards need room for rounded-rect AA before the tab viewport clips them.
  constexpr float kTabViewportClipInset = 1.0F;

  float tabContentHeight(float viewportHeight) {
    return std::max(1.0F, std::floor(viewportHeight - kTabViewportClipInset));
  }

} // namespace

ControlCenterPanel::ControlCenterPanel(const ControlCenterServices& services) {
  m_hasPowerServices = services.upower != nullptr || services.powerProfiles != nullptr;
  WaylandConnection* wayland = services.platform != nullptr ? &services.platform->wayland() : nullptr;
  m_config = services.config;
  m_mpris = services.mpris;
  m_notificationManager = services.notifications;
  m_dependencies = services.dependencies;
  m_tabs[tabIndex(TabId::Home)] = std::make_unique<HomeTab>(services);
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
  m_tabs[tabIndex(TabId::ScreenTime)] = std::make_unique<ScreenTimeTab>(services.screenTime, services.config);
  m_tabs[tabIndex(TabId::Power)] = std::make_unique<PowerTab>(services.upower, services.powerProfiles);
  m_tabButtons.fill(nullptr);
}

LayoutSize ControlCenterPanel::viewSize(TabId tab) const {
  const float base =
      m_config ? static_cast<float>(m_config->config().controlCenter.width) : ControlCenterConfig::kDefaultWidth;
  const auto mode = sidebarModeForOpen(pendingOpenContext());
  const float sidebar = mode == ControlCenterSidebarMode::Full ? 180.0F
      : mode == ControlCenterSidebarMode::Compact              ? 72.0F
                                                               : 0.0F;
  const auto size = [this, sidebar](float width, float height) {
    return LayoutSize{scaled(width + sidebar), scaled(height)};
  };
  switch (tab) {
  case TabId::Home:
    return size(base + 24, 404);
  case TabId::Wallpaper:
    return size(base + 160, 568);
  case TabId::Calendar:
    return size(base + 142, 502);
  case TabId::System:
    return size(base + 232, 578);
  case TabId::Notifications:
    return size(base, 500);
  case TabId::Media:
    return size(std::max(560.0F, base - 88), 400);
  default:
    return size(base, 520);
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
  const float minimum = scaled(m_activeTab == TabId::Notifications ? 220.0F : 260.0F) - 2 * scaled(Style::panelPadding);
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
  const ControlCenterSidebarMode sidebarMode = sidebarModeForOpen(pendingOpenContext());
  m_compact = sidebarMode == ControlCenterSidebarMode::Compact;
  m_showSidebar = sidebarMode != ControlCenterSidebarMode::None;

  auto rootLayout = ui::row({
      .out = &m_rootLayout,
      .align = FlexAlign::Stretch,
      .gap = Style::panelPadding * scale,
      .padding = 0.0F,
  });

  if (m_showSidebar) {
    auto sidebar = ui::column({
        .out = &m_sidebar,
        .align = FlexAlign::Start,
        .gap = 0.0F,
        .padding = Style::spaceMd * scale,
        .fillWidth = false,
        .fillHeight = true,
        .configure = [this, scale](Flex& column) {
          column.setFill(colorSpecFromRole(ColorRole::SurfaceContainer, panelCardOpacity()));
          column.setStyleRadius(Style::radiusXl, scale);
        },
    });

    auto sidebarScrollArea = ui::inputArea({});
    sidebarScrollArea->setParticipatesInLayout(false);
    sidebarScrollArea->setZIndex(-1);
    m_sidebarScrollArea = sidebarScrollArea.get();
    wireSidebarScroll(m_sidebarScrollArea);
    sidebar->addChild(std::move(sidebarScrollArea));

    const std::optional<float> sidebarScrollWidth =
        m_compact ? std::optional<float>{Style::controlHeightSm * scale} : std::nullopt;

    auto sidebarScroll = ui::scrollView({
        .out = &m_sidebarScrollView,
        .state = &m_sidebarScrollState,
        .contentScale = scale,
        .scrollbarVisible = true,
        .viewportPaddingH = 0.0F,
        .viewportPaddingV = 0.0F,
        .fillWidth = false,
        .fillHeight = true,
        .width = sidebarScrollWidth,
        .configure = [](ScrollView& scrollView) {
          scrollView.clearFill();
          scrollView.clearBorder();
        },
    });

    auto sidebarNav = std::make_unique<RovingListNavHost>(RovingListNavController::Options{
        .axis = RovingListNavAxis::Vertical,
        .mode = RovingListNavMode::FollowFocus,
        .keepItemsInTabOrder = false,
        .wrap = true,
        .scrollIntoView = [this](const Node* node) { scrollSidebarNodeIntoView(node); },
        .syncIndexFromSelection = {},
    });
    sidebarNav->setTabFocusKey("control-center.sidebar");
    if (!m_compact) {
      sidebarNav->setAlign(FlexAlign::Stretch);
      sidebarNav->setFillWidth(true);
    } else {
      sidebarNav->setAlign(FlexAlign::Start);
    }
    sidebarNav->setGap(Style::spaceXs * scale);
    m_sidebarNav = sidebarNav.get();

    for (const auto& tab : kTabs) {
      const std::size_t idx = tabIndex(tab.id);
      const auto onClick = [this, id = tab.id] {
        m_requestedTab = id;
        PanelManager::instance().refresh();
      };
      sidebarNav->addChild(
          ui::button({
              .out = &m_tabButtons[idx],
              .text = m_compact ? std::optional<std::string>{} : std::optional<std::string>{i18n::tr(tab.titleKey)},
              .glyph = tab.glyph,
              .glyphSize = 21.0F * scale,
              .contentAlign = m_compact ? ButtonContentAlign::Center : ButtonContentAlign::Start,
              .variant = ButtonVariant::Tab,
              .tooltip = m_compact ? i18n::tr(tab.titleKey) : std::string{},
              .minWidth = m_compact ? std::optional<float>{Style::controlHeightSm * scale} : std::optional<float>{},
              .minHeight = Style::controlHeightSm * scale,
              .paddingV = Style::spaceXs * scale,
              .paddingH = (m_compact ? Style::spaceXs : Style::spaceSm) * scale,
              .gap = Style::spaceSm * scale,
              .styleRadius = Style::radiusLg,
              .styleRadiusScale = scale,
              .onClick = onClick,
              .configure = [this, scale](Button& button) {
                button.setHoverSuppressed(true);
                if (button.label() != nullptr) {
                  button.label()->setFontWeight(FontWeight::Bold);
                  button.label()->setFontSize(Style::fontSizeBody * scale);
                }
                wireSidebarScroll(button.inputArea());
              },
          })
      );
      sidebarNav->registerItem(m_tabButtons[idx], onClick);
    }

    if (sidebarScroll->content() != nullptr) {
      if (!m_compact) {
        sidebarScroll->content()->setAlign(FlexAlign::Stretch);
      }
      sidebarScroll->content()->addChild(std::move(sidebarNav));
    }
    sidebar->addChild(std::move(sidebarScroll));
    rootLayout->addChild(std::move(sidebar));
  }

  // Child controls keep their own buttons. Unclaimed thumb presses bubble up here.
  using noctalia::bar::Gesture;
  std::uint32_t buttons = 0;
  for (auto gesture : {Gesture::Back, Gesture::Forward}) {
    for (auto button : noctalia::bar::buttonsForGesture(gesture)) {
      buttons |= InputArea::buttonMask(button);
    }
  }
  auto navigation = ui::inputArea({
      .acceptedButtons = buttons,
      .focusable = false,
      .tabStop = false,
      .onPress = [this](const InputArea::PointerData& data) {
        if (!data.pressed) {
          return;
        }
        const auto gesture = noctalia::bar::gestureForButton(data.button);
        if (gesture == Gesture::Back) {
          navigateHistory(-1);
        } else if (gesture == Gesture::Forward) {
          navigateHistory(1);
        }
      },
  });
  navigation->addChild(std::move(rootLayout));
  setRoot(std::move(navigation));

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
  if (m_sidebar != nullptr) {
    m_sidebar->setFill(colorSpecFromRole(ColorRole::SurfaceContainer, opacity));
  }
}

void ControlCenterPanel::doLayout(Renderer& renderer, float width, float height) {
  if (m_rootLayout == nullptr || m_content == nullptr || m_tabBodies == nullptr) {
    return;
  }

  if (!m_compact && m_showSidebar) {
    layoutFullSidebarWidth(renderer);
  }

  root()->setFrameSize(width, height);
  m_rootLayout->setSize(width, height);
  m_rootLayout->layout(renderer);
  if (m_outgoing) {
    // Keep the previous view at its original size while the card changes shape.
    const float offset = std::round((m_content->width() - m_outgoing->width()) * 0.5F);
    m_outgoing->setPosition(m_content->x() + offset, m_content->y());
  }

  const float bodyWidth = m_tabBodies->width();
  const float bodyHeight = m_tabBodies->height();
  const float bodyContentHeight = tabContentHeight(bodyHeight);

  if (m_sidebarScrollArea != nullptr && m_sidebar != nullptr) {
    m_sidebarScrollArea->setPosition(0.0F, 0.0F);
    m_sidebarScrollArea->setSize(m_sidebar->width(), m_sidebar->height());
  }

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
  if (m_outgoing && m_outgoing->opacity() <= 0.0F) {
    finishTransition();
  }
  if (!m_body || m_activeTab != m_requestedTab) {
    loadTab(m_requestedTab);
  }
  syncTabVisibility();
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
  if (auto& tab = m_tabs[tabIndex(m_activeTab)]; tab != nullptr && tab->handleKey(sym, modifiers, pressed, preedit)) {
    return true;
  }
  if (!m_showSidebar || m_sidebarNav == nullptr || m_sidebarScrollView == nullptr || m_content == nullptr) {
    return false;
  }

  const SplitPaneFocusConfig panes{
      .sidebarFocus = m_sidebarNav->focusArea(),
      .sidebarRoot = m_sidebarScrollView,
      .contentRoot = m_content,
      .headerFocus = nullptr,
  };
  auto& dispatcher = PanelManager::instance().inputDispatcher();
  const SplitPaneFocusResult splitResult =
      handleSplitPaneFocusNavigation(dispatcher, panes, sym, modifiers, pressed, preedit);
  return splitResult == SplitPaneFocusResult::Consumed;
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
  m_sidebar = nullptr;
  m_sidebarScrollView = nullptr;
  m_sidebarScrollState = {};
  m_sidebarNav = nullptr;
  m_sidebarScrollArea = nullptr;
  m_content = nullptr;
  m_contentDismissArea = nullptr;
  m_tabBodies = nullptr;
  m_tabButtons.fill(nullptr);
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
    case TabId::ScreenTime:
      return false;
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
  case TabId::ScreenTime:
    return cfg.shell.screenTimeEnabled;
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

void ControlCenterPanel::syncTabVisibility() {
  for (const auto& meta : kTabs) {
    if (auto* button = m_tabButtons[tabIndex(meta.id)]) {
      button->setVisible(isTabShown(meta.id));
      button->setSelected(meta.id == m_activeTab);
    }
  }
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

void ControlCenterPanel::wireSidebarScroll(InputArea* area) {
  if (area == nullptr) {
    return;
  }
  area->setOnAxis([this](const InputArea::PointerData& data) {
    if (data.axis != WL_POINTER_AXIS_VERTICAL_SCROLL) {
      return;
    }
    const float steps = data.scrollSteps();
    if (steps == 0.0F) {
      return;
    }
    selectAdjacentVisibleTab(steps > 0.0F ? 1 : -1);
  });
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
  if (!m_outgoing) {
    return;
  }
  if (m_animations) {
    m_animations->cancelForOwner(m_outgoing);
  }
  m_tabs[tabIndex(m_previousTab)]->onClose();
  m_rootLayout->removeChild(m_outgoing);
  m_outgoing = nullptr;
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
  if (m_body) {
    auto& input = PanelManager::instance().inputDispatcher();
    // Hit testing moves to the incoming view. Keep the outgoing button highlighted until it fades out.
    if (auto* area = input.hoveredArea(); isNodeInSubtree(area, m_content)) {
      if (auto* button = dynamic_cast<Button*>(area->parent())) {
        button->setHoveredVisual(true);
      }
    }
    if (!m_sidebarNav || input.focusedArea() != m_sidebarNav->focusArea()) {
      input.setFocus(nullptr);
    }
    m_tabs[tabIndex(m_activeTab)]->setActive(false);
    m_previousTab = m_activeTab;
    m_outgoing = m_content;
    m_outgoing->setParticipatesInLayout(false);
    m_outgoing->setHitTestVisible(false);
    m_outgoing->setExcludeSubtreeFromTabOrder(true);
    m_outgoing->setOpacity(1.0F);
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
  if (m_outgoing && m_animations && MotionService::instance().enabled()) {
    m_content->setOpacity(0.0F);
    m_animations->animate(
        0.0F, 1.0F, Style::animNormal + Style::animFast, Easing::EaseInOutQuad,
        [incoming = m_content, outgoing = m_outgoing](float progress) {
          outgoing->setOpacity(1.0F - progress);
          incoming->setOpacity(progress);
        },
        [] { PanelManager::instance().refreshPanel("control-center"); }, m_outgoing
    );
  } else {
    finishTransition();
  }
  auto body = view.create();
  body->setParticipatesInLayout(false);
  m_body = body.get();
  m_tabBodies->addChild(std::move(body));
  view.setActive(true);
  if (m_sidebarNav) {
    m_sidebarNav->notifyExternalSelectionChanged();
  }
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

bool ControlCenterPanel::isDirectSectionOpenContext(std::string_view context) const {
  if (context.empty() || context == "home") {
    return false;
  }
  return std::ranges::any_of(kTabs, [&](const auto& tab) { return tab.id != TabId::Home && context == tab.key; });
}

ControlCenterSidebarMode ControlCenterPanel::sidebarModeForOpen(std::string_view context) const {
  if (m_config == nullptr) {
    return ControlCenterSidebarMode::None;
  }
  const auto& cc = m_config->config().controlCenter;
  return isDirectSectionOpenContext(context) ? cc.sidebarSectionMode : cc.sidebarMode;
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

void ControlCenterPanel::layoutFullSidebarWidth(Renderer& renderer) {
  if (m_sidebarScrollView == nullptr || m_sidebarNav == nullptr) {
    return;
  }

  const float scale = contentScale();
  const float fontSize = Style::fontSizeBody * scale;
  const float paddingH = Style::spaceSm * scale * 2.0F;
  const float gap = Style::spaceSm * scale;
  const float glyphW = 21.0F * scale;

  float maxTabWidth = 0.0F;
  for (const auto& meta : kTabs) {
    if (!isTabVisible(meta.id)) {
      continue;
    }
    const TextMetrics text = renderer.measureText(i18n::tr(meta.titleKey), fontSize, {FontWeight::Bold});
    maxTabWidth = std::max(maxTabWidth, paddingH + glyphW + gap + text.width);
  }

  const float minWidth = Style::controlHeightSm * scale;
  const float contentWidth = std::max(minWidth, std::ceil(maxTabWidth));

  // Scrollbar gutter lives inside the scroll viewport; reserve it only when the nav overflows.
  float targetWidth = contentWidth;
  const float scrollHeight = m_sidebarScrollView->height();
  if (scrollHeight > 0.0F) {
    LayoutConstraints navConstraints;
    navConstraints.setExactWidth(contentWidth);
    const float navHeight = m_sidebarNav->measure(renderer, navConstraints).height;
    if (navHeight > scrollHeight + 0.5F) {
      targetWidth = contentWidth + m_sidebarScrollView->scrollbarGutter();
    }
  }

  if (std::abs(m_sidebarScrollView->width() - targetWidth) > 0.5F) {
    m_sidebarScrollView->setSize(targetWidth, m_sidebarScrollView->height());
  }
}

void ControlCenterPanel::scrollSidebarNodeIntoView(const Node* node) {
  if (node == nullptr || m_sidebarScrollView == nullptr) {
    return;
  }
  scrollNodeIntoScrollView(*m_sidebarScrollView, &m_sidebarScrollState, *node, Style::spaceXs * contentScale());
  PanelManager::instance().requestLayout();
}

void ControlCenterPanel::scrollFocusedInputIntoView(InputArea* area) {
  // Pointer focus precedes hit testing within a grid. Scrolling here would move the tile under the click.
  if (!area || !InputDispatcher::keyboardModality()) {
    return;
  }

  if (m_sidebarScrollView && isNodeInSubtree(area, m_sidebarScrollView->content())) {
    scrollSidebarNodeIntoView(area);
    return;
  }
  if (auto* scrollView = findEnclosingScrollView(area);
      scrollView && area->height() < scrollView->contentViewportHeight()) {
    scrollNodeIntoScrollView(*scrollView, nullptr, *area, Style::spaceMd * contentScale());
    PanelManager::instance().requestLayout();
  }
}
