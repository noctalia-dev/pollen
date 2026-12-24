#include "shell/launcher/launcher_panel.h"

#include "config/config_service.h"
#include "config/schema/ranges.h"
#include "core/deferred_call.h"
#include "core/input/key_modifiers.h"
#include "core/input/keybind_matcher.h"
#include "core/ui_phase.h"
#include "i18n/i18n.h"
#include "icons/desktop_entry.h"
#include "render/core/async_texture_cache.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/node.h"
#include "shell/launcher/launcher_navigation.h"
#include "shell/launcher/launcher_pins.h"
#include "shell/launcher/launcher_result_tiles.h"
#include "shell/panel/panel_manager.h"
#include "system/distro_info.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>

namespace {

  using View = LauncherCategories::View;

  constexpr float kStartMenuSidebarWidth = 4 * Style::controlHeightLg;
  constexpr float kLauncherAvatarSize = Style::controlHeight;
  constexpr std::string_view kWallpaperProviderId = "Wallpaper";
  constexpr std::string_view kEmojiProviderId = "Emoji";
  constexpr std::string_view kSessionProviderId = "Session";

} // namespace

LauncherPanel::LauncherPanel(ConfigService& config, const AccountsService* accounts, AsyncTextureCache& asyncTextures)
    : m_config(config), m_asyncTextures(asyncTextures), m_avatar(config, accounts),
      m_providers(
          config,
          {
              .resultsChanged = [this] { reapplyCurrentQuery(); },
              .queryRequested = [this](const std::string& query) { setQuery(query); },
              .activationDone = [this](
                                    const LauncherProvider& provider, const std::string& resultId, bool copied
                                ) { finishActivation(provider, resultId, copied); },
          }
      ),
      m_appMenu(
          config,
          {
              .activate = [this](const LauncherResult& result) { activateResult(result); },
              .pinsChanged = [this] { reapplyCurrentQuery(); },
          }
      ),
      m_resultsView(
          config,
          {
              .activateSelected = [this] { activateSelected(); },
              .openMenu = [this](
                              const LauncherResult& result, float anchorX, float anchorY
                          ) { return m_appMenu.open(result, contentScale(), anchorX, anchorY); },
              .reorderPinned =
                  [this](std::string_view source, std::string_view target) {
                    auto pinned = launcher_pins::reordered(m_config.config().shell.launcher.pinned, source, target);
                    if (pinned.has_value()
                        && m_config.setOverride({"shell", "launcher", "pinned"}, std::move(*pinned))) {
                      reapplyCurrentQuery();
                    }
                  },
          }
      ) {}

LauncherPanel::~LauncherPanel() = default;

bool LauncherPanel::usesBrowserLayout() const {
  return m_scopedProviderId.empty() && m_config.config().shell.launcher.layout != ShellConfig::LauncherLayout::Simple;
}

float LauncherPanel::preferredWidth() const {
  const float browserWidth = static_cast<float>(m_config.config().shell.launcher.width);
  return scaled(
      usesBrowserLayout() ? browserWidth : static_cast<float>(*pollen::desktop::config::schema::kLauncherWidthRange.min)
  );
}

float LauncherPanel::preferredHeight() const {
  return scaled((usesBrowserLayout() ? 14 : 11) * Style::controlHeightLg);
}

float LauncherPanel::measureContentHeight(Renderer& renderer, float) {
  // Only standalone dmenu fits its initial list. Browsing keeps the navigation under the pointer.
  const float chrome = m_container->height() - m_resultsView.height();
  if (m_scopedResultCount == 0) {
    return chrome + scaled(3 * Style::controlHeightLg);
  }
  return chrome + m_resultsView.listHeight(renderer, m_scopedResultCount);
}

PanelPlacement LauncherPanel::panelPlacement() const noexcept {
  return m_config.config().shell.panel.launcherPlacement;
}

void LauncherPanel::finishActivation(
    const LauncherProvider& provider, const std::string& resultId, bool copied, bool appLaunch
) {
  m_providers.recordActivation(provider, resultId);
  PanelManager::instance().closePanel(false);
  if (copied && provider.supportsAutoPaste() && m_onCopiedActivation) {
    m_onCopiedActivation();
  }
  if (appLaunch && m_onAppLaunch) {
    m_onAppLaunch();
  }
}

void LauncherPanel::setScopedProvider(std::string_view providerId, std::string_view placeholder) {
  m_scopedProviderId = providerId;
  m_scopedPlaceholder = placeholder;
  if (m_input != nullptr) {
    m_input->setPlaceholder(
        m_scopedPlaceholder.empty() ? i18n::tr("launcher.search-placeholder") : m_scopedPlaceholder
    );
  }
}

void LauncherPanel::create() {
  m_browserMode = usesBrowserLayout();
  const bool startMenu =
      m_browserMode && m_config.config().shell.launcher.layout == ShellConfig::LauncherLayout::StartMenu;
  using CategoryLayout = LauncherCategories::Layout;
  m_categories.setLayout(
      startMenu           ? CategoryLayout::Sidebar
          : m_browserMode ? CategoryLayout::Tabs
                          : CategoryLayout::Strip
  );
  const float scale = contentScale();

  auto input = ui::input({
      .out = &m_input,
      .placeholder = m_scopedPlaceholder.empty() ? i18n::tr("launcher.search-placeholder") : m_scopedPlaceholder,
      .font = TextFont{.size = Style::fontSizeBody * scale},
      .controlHeight = Style::controlHeight * scale,
      .horizontalPadding = 0.0F,
      .clearButtonEnabled = true,
      .frameVisible = false,
      .surfaceOpacity = panelCardOpacity(),
      .flexGrow = 1.0F,
      .onChange =
          [this](const std::string& text) {
            if (m_launcherProviderViewId == kSessionProviderId) {
              m_sessionReturnView.reset();
            }
            m_launcherProviderViewId.clear();
            onInputChanged(text);
            if (m_input == nullptr) {
              return;
            }
            const std::string preview = launcherSingleLine(text);
            if (preview != text) {
              m_input->setValue(preview);
            }
          },
      .onSubmit = [this](const std::string& /*text*/) { activateSelected(); },
      .onKeyEvent = [this](std::uint32_t sym, std::uint32_t modifiers) { return handleKeyEvent(sym, modifiers); },
  });
  if (m_input != nullptr && m_input->inputArea() != nullptr) {
    m_input->inputArea()->setTabFocusKey("launcher.search");
  }

  const bool inlineSearch = m_browserMode && !startMenu;
  auto search = ui::row(
      {.out = &m_launcherToolbar,
       .align = FlexAlign::Center,
       .gap = Style::spaceSm * scale,
       .paddingH = Style::spaceMd * scale,
       .fill = colorSpecFromRole(ColorRole::SurfaceContainer, panelCardOpacity()),
       .styleRadius = Style::radiusLg,
       .styleRadiusScale = scale,
       .fillWidth = !inlineSearch,
       .height = Style::controlHeightLg * scale,
       .flexGrow = inlineSearch ? 1.0F : 0.0F},
      ui::glyph(
          {.glyph = "search",
           .glyphSize = Style::fontSizeHeader * scale,
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
      ),
      std::move(input)
  );

  auto categoryFilter = std::make_unique<LauncherNavigation>(scale, "launcher.categories");
  m_categoryFilter = categoryFilter.get();
  categoryFilter->setVisible(false);
  categoryFilter->setParticipatesInLayout(false);

  const auto action = [this, scale](
                          Button** out, std::string glyph, std::string tooltip, std::string key,
                          std::function<void()> onClick, float size = Style::controlHeightSm
                      ) {
    auto button = ui::button({
        .out = out,
        .glyph = std::move(glyph),
        .glyphSize = Style::fontSizeHeader * scale,
        .controlHeight = size * scale,
        .variant = ButtonVariant::Ghost,
        .surfaceOpacity = panelCardOpacity(),
        .tooltip = std::move(tooltip),
        .padding = 0.0F,
        .styleRadius = Style::radiusMd,
        .styleRadiusScale = scale,
        .width = size * scale,
        .onClick = std::move(onClick),
    });
    button->inputArea()->setTabFocusKey(std::move(key));
    return button;
  };

  auto body = ui::column({
      .align = FlexAlign::Stretch,
      .fillWidth = !startMenu,
      .flexGrow = 1.0F,
  });
  std::unique_ptr<Button> settingsButton;
  if (m_browserMode) {
    body->setGap(Style::spaceMd * scale);
    // Tab switches slide the results viewport sideways. Clip so that travel
    // stays inside the panel instead of painting outside the panel.
    // The scrollbar sits in the panel's padding.
    body->setClipChildren(true, Style::panelPadding * scale);
    auto navigationRow = ui::row({
        .align = FlexAlign::Center,
        .justify = FlexJustify::SpaceBetween,
        .gap = Style::spaceSm * scale,
        .minHeight = (startMenu ? Style::controlHeight : 0.0F) * scale,
        .fillWidth = true,
    });
    if (startMenu) {
      navigationRow->addChild(
          ui::label({
              .out = &m_startMenuHeading,
              .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold},
              .color = colorSpecFromRole(ColorRole::Primary),
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
              .flexGrow = 1.0F,
          })
      );
    } else {
      auto navigation = std::make_unique<LauncherNavigation>(scale, "launcher.navigation");
      m_launcherNavigation = navigation.get();
      navigation->setFlexGrow(1.0F);
      navigationRow->addChild(std::move(navigation));
    }
    // Reserve the toolbar width so changing the available actions cannot toggle tab labels.
    const bool showSettings = m_config.config().shell.launcher.showSettingsButton;
    const int slots = m_config.config().shell.launcher.trackUsage
        + m_config.config().shell.launcher.showIcons
        + (showSettings && !startMenu);
    const float actionWidth = static_cast<float>(slots) * (Style::controlHeightSm + Style::spaceXs);
    auto navigationActions = ui::row(
        {.align = FlexAlign::Center,
         .justify = FlexJustify::End,
         .gap = Style::spaceXs * scale,
         .minWidth = std::max(0.0F, actionWidth - Style::spaceXs) * scale},
        action(
            &m_launcherUsageButton, "sort-ascending-letters", {}, "launcher.sort-by-usage",
            [this] {
              m_config.setOverride(
                  {"shell", "launcher", "sort_by_usage"}, !m_config.config().shell.launcher.sortByUsage
              );
            }
        ),
        action(&m_launcherGridButton, "layout-grid", {}, "launcher.grid-view", [this] {
          if (m_resultsView.supportsGrid()) {
            m_config.setOverride({"shell", "launcher", "app_grid"}, !m_config.config().shell.launcher.appGrid);
          }
        })
    );
    if (showSettings) {
      settingsButton = action(
          &m_launcherSettingsButton, "settings", i18n::tr("launcher.browser.actions.settings"), "launcher.settings",
          [] { PanelManager::instance().openSettingsWindow(); }
      );
      if (!startMenu) {
        navigationActions->addChild(std::move(settingsButton));
      }
    }
    navigationRow->addChild(std::move(navigationActions));
    body->addChild(std::move(navigationRow));
    body->addChild(std::move(categoryFilter));
  }

  body->addChild(m_resultsView.create(presentation({})));

  auto container = ui::column({
      .out = &m_container,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
      .fillWidth = true,
      .fillHeight = true,
  });
  if (!inlineSearch) {
    container->addChild(std::move(search));
  }
  if (m_browserMode) {
    auto toolbar = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceMd * scale,
        .fillWidth = true,
    });
    const float toolbarSideWidth = std::round((startMenu ? Style::controlHeightSm : kLauncherAvatarSize) * scale);
    toolbar->addChild(
        m_avatar.create(scale, toolbarSideWidth, (startMenu ? Style::controlHeightSm : Style::controlHeight) * scale)
    );
    if (startMenu) {
      toolbar->addChild(
          ui::label({
              .text = sessionDisplayName(),
              .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold},
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
              .flexGrow = 1.0F,
          })
      );
      if (settingsButton != nullptr) {
        toolbar->addChild(std::move(settingsButton));
      }
    } else {
      toolbar->addChild(std::move(search));
    }
    const bool showSessionButton = m_config.config().shell.launcher.showSessionButton;
    const bool searchOnTop =
        m_config.config().shell.launcher.searchPosition == ShellConfig::LauncherSearchPosition::Top;
    if (showSessionButton) {
      toolbar->addChild(action(
          &m_launcherPowerButton, "shutdown", i18n::tr("launcher.browser.actions.power"), "launcher.power",
          [this] { showSessionActions(); }, startMenu ? Style::controlHeightSm : kLauncherAvatarSize
      ));
    } else if (inlineSearch) {
      toolbar->addChild(ui::row({.width = toolbarSideWidth}));
    }
    if (startMenu) {
      const bool iconsOnly = m_config.config().shell.launcher.categoryIconsOnly;
      const float sidebarWidth = (iconsOnly ? Style::controlHeightLg : kStartMenuSidebarWidth) * scale;
      auto sidebar = ui::scrollView({
          .contentScale = scale,
          .viewportPaddingV = 0.0F,
          .minWidth = sidebarWidth,
          .fillHeight = true,
          .width = sidebarWidth,
      });
      sidebar->content()->setAlign(FlexAlign::Stretch);
      auto navigation = std::make_unique<LauncherNavigation>(scale, "launcher.navigation", sidebar.get());
      m_startMenuSidebar = navigation.get();
      sidebar->content()->addChild(std::move(navigation));
      container->addChild(
          ui::row(
              {.align = FlexAlign::Stretch, .gap = Style::spaceMd * scale, .flexGrow = 1.0F}, std::move(sidebar),
              ui::separator({.gradientEdges = true}), std::move(body)
          )
      );
      container->addChild(ui::separator({.gradientEdges = true}));
      container->addChild(std::move(toolbar));
    } else if (searchOnTop) {
      container->addChild(std::move(toolbar));
      container->addChild(std::move(body));
    } else {
      container->addChild(std::move(body));
      container->addChild(std::move(toolbar));
    }
  } else {
    container->addChild(std::move(categoryFilter));
    container->addChild(std::move(body));
  }
  setRoot(std::move(container));

  if (m_animations != nullptr) {
    root()->setAnimationManager(m_animations);
  }
}

LauncherResultsView::Presentation LauncherPanel::presentation(const std::vector<LauncherResult>& results) const {
  using EmptyState = LauncherResultsView::EmptyState;
  const auto providerSupportsGrid = [this](std::string_view id) {
    const LauncherProvider* provider = m_providers.find(id);
    return provider != nullptr && provider->supportsGrid();
  };
  const bool browsingPins = m_query.empty() && m_categories.selection().view == View::Pinned;
  return {
      .scale = contentScale(),
      .cardOpacity = panelCardOpacity(),
      .gridSupported = m_showingProviderOverview
          || (m_resultProviderId.empty()
                  ? std::ranges::all_of(results, providerSupportsGrid, &LauncherResult::providerId)
                  : providerSupportsGrid(m_resultProviderId)),
      .wallpaper = m_resultProviderId == kWallpaperProviderId,
      .reorderable =
          browsingPins && m_resultProviderId.empty() && (m_startMenuSidebar == nullptr || !shouldSortByUsage()),
      .showPinMarker = !browsingPins,
      .singleRowItems = m_showingProviderOverview || m_resultProviderId == kSessionProviderId ? m_allResults.size() : 0,
      .emptyState = m_query.empty() ? EmptyState::TypeToSearch
          : m_anyProviderLoading    ? EmptyState::Loading
                                    : EmptyState::NoResults,
  };
}

bool LauncherPanel::showingStartMenuPins() const {
  return m_startMenuSidebar != nullptr
      && m_categories.selection().view == View::Pinned
      && m_query.empty()
      && m_resultProviderId.empty();
}

bool LauncherPanel::shouldSortByUsage() const {
  return m_config.config().shell.launcher.trackUsage && m_config.config().shell.launcher.sortByUsage;
}

void LauncherPanel::onPanelCardOpacityChanged(float opacity) {
  if (m_input != nullptr) {
    m_input->setSurfaceOpacity(opacity);
  }
  if (m_launcherToolbar != nullptr) {
    m_launcherToolbar->setFill(colorSpecFromRole(ColorRole::SurfaceContainer, opacity));
  }
  for (Button* button : {
           m_launcherUsageButton,
           m_launcherGridButton,
           m_launcherSettingsButton,
           m_launcherPowerButton,
       }) {
    if (button != nullptr) {
      button->setSurfaceOpacity(opacity);
    }
  }
}

void LauncherPanel::doLayout(Renderer& renderer, float width, float height) {
  if (m_container == nullptr || m_input == nullptr) {
    return;
  }

  if (m_categoryFilterRebuildPending) {
    rebuildCategoryFilter();
  }
  m_resultsView.setPresentation(presentation(m_resultsView.results()));
  updateLauncherOptionButtons();
  m_resultsView.prepareLayout(renderer, m_startMenuSidebar != nullptr ? m_resultsView.width() : width);

  m_container->setSize(width, height);
  m_container->layout(renderer);
  bool navigationChanged = false;
  for (auto* strip : {m_startMenuSidebar, m_launcherNavigation, m_categoryFilter}) {
    if (strip != nullptr && strip->fit(renderer)) {
      navigationChanged = true;
    }
  }
  if (m_resultsView.fitRows(renderer) || navigationChanged) {
    m_container->layout(renderer);
  }
}

void LauncherPanel::doUpdate(Renderer& renderer) {
  if (m_browserMode) {
    m_avatar.sync(renderer);
  }
}

void LauncherPanel::showProviderOverview() {
  const std::string prefix = m_config.config().shell.launcher.providerPrefix;
  if (!prefix.empty()) {
    m_resultsView.queueTransition(LauncherResultsView::Transition::Forward);
    setQuery(prefix);
  }
}

void LauncherPanel::showSessionActions() {
  if (m_launcherProviderViewId == kSessionProviderId && m_sessionReturnView.has_value()) {
    BrowserViewState previous = std::move(*m_sessionReturnView);
    m_sessionReturnView.reset();
    m_categories.restore(std::move(previous.selection));
    m_launcherProviderViewId = std::move(previous.providerViewId);
    m_resultsView.queueTransition(LauncherResultsView::Transition::Backward);
    if (m_input != nullptr) {
      m_input->setValue(launcherSingleLine(previous.query));
    }
    m_resultsView.scrollToTop();
    onInputChanged(previous.query);
    return;
  }

  const LauncherProvider* provider = m_providers.find(kSessionProviderId);
  if (provider == nullptr || provider->prefix().empty()) {
    return;
  }
  m_sessionReturnView = BrowserViewState{
      .selection = m_categories.selection(),
      .query = m_query,
      .providerViewId = m_launcherProviderViewId,
  };
  m_resultsView.queueTransition(LauncherResultsView::Transition::Forward);
  m_launcherProviderViewId = kSessionProviderId;
  if (m_input != nullptr) {
    m_input->setValue("");
  }
  m_resultsView.scrollToTop();
  onInputChanged("");
}

void LauncherPanel::onOpen(std::string_view context) {
  m_providers.onOpen();

  // Pick up apps installed since the last scan (notably Nix profile swaps that
  // inotify cannot observe). Cheap stat-only check; only rescans on real change.
  refreshDesktopEntriesIfSourcesChanged();

  m_categories.reset();
  m_categoryFilterRebuildPending = true;
  m_applyDefaultViewPending = m_browserMode;
  m_showingProviderOverview = false;
  m_forceCategoryFilterVisible = false;
  m_launcherProviderViewId.clear();
  m_sessionReturnView.reset();

  m_openContext = context;
  const std::string initialValue(context);
  if (m_input != nullptr) {
    m_input->setPlaceholder(
        m_scopedPlaceholder.empty() ? i18n::tr("launcher.search-placeholder") : m_scopedPlaceholder
    );
    m_input->setValue(launcherSingleLine(initialValue));
  }
  m_resultsView.scrollToTop();
  onInputChanged(initialValue);
  m_scopedResultCount = m_resultsView.results().size();
}

void LauncherPanel::onClose() {
  m_appMenu.close();
  DeferredCall::callLater([&asyncTextures = m_asyncTextures] { asyncTextures.trimUnused(0); });

  m_providers.onClose();

  m_query.clear();
  m_resultProviderId.clear();
  m_allResults.clear();
  m_scopedProviderId.clear();
  m_scopedPlaceholder.clear();
  m_categories.reset();
  m_categoryFilterRebuildPending = false;
  m_applyDefaultViewPending = false;
  m_showingProviderOverview = false;
  m_forceCategoryFilterVisible = false;
  m_launcherProviderViewId.clear();
  m_sessionReturnView.reset();
  m_resultsView.onClose();

  // The scene tree (and all nodes) is destroyed by PanelManager after onClose().
  m_container = nullptr;
  m_input = nullptr;
  m_categoryFilter = nullptr;
  m_launcherToolbar = nullptr;
  m_launcherNavigation = nullptr;
  m_startMenuSidebar = nullptr;
  m_startMenuHeading = nullptr;
  m_launcherSettingsButton = nullptr;
  m_launcherUsageButton = nullptr;
  m_launcherGridButton = nullptr;
  m_launcherPowerButton = nullptr;
  m_avatar.onClose();
  clearReleasedRoot();
}

void LauncherPanel::onIconThemeChanged() { reapplyCurrentQuery(); }

void LauncherPanel::reapplyCurrentQuery() {
  // Providers and config reloads can ask while the panel is closed, when there is no scene to refresh.
  if (m_input == nullptr) {
    return;
  }

  std::string selectedProvider;
  std::string selectedId;
  if (const LauncherResult* selected = m_resultsView.selected()) {
    selectedProvider = selected->providerId;
    selectedId = selected->id;
  }

  onInputChanged(m_query);
  m_resultsView.select(selectedProvider, selectedId);
}

void LauncherPanel::setQuery(const std::string& query) {
  if (m_input == nullptr) {
    return;
  }
  if (m_launcherProviderViewId == kSessionProviderId) {
    m_sessionReturnView.reset();
  }
  m_launcherProviderViewId.clear();
  m_input->setValue(launcherSingleLine(query));
  m_resultsView.scrollToTop();
  onInputChanged(query);
}

InputArea* LauncherPanel::initialFocusArea() const { return m_input != nullptr ? m_input->inputArea() : nullptr; }

bool LauncherPanel::ignorePointerEvent() const { return m_config.config().shell.launcher.ignoreMouse; }

bool LauncherPanel::handleGlobalKey(
    std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit, bool /*repeat*/
) {
  if (!pressed || preedit) {
    return false;
  }

  if (KeybindMatcher::matches(KeybindAction::CategoryPrevious, sym, modifiers)) {
    cycleCategories(-1);
    return true;
  }
  if (KeybindMatcher::matches(KeybindAction::CategoryNext, sym, modifiers)) {
    cycleCategories(1);
    return true;
  }

  auto& dispatcher = PanelManager::instance().inputDispatcher();
  InputArea* const focused = dispatcher.focusedArea();
  if (focused != nullptr) {
    const bool onInput = (m_input != nullptr && focused == m_input->inputArea());
    if (!onInput && !m_resultsView.contains(focused)) {
      return false;
    }
  }

  return handleKeyEvent(sym, modifiers);
}

void LauncherPanel::onInputChanged(const std::string& text) {
  m_query = text;
  if (m_launcherNavigation != nullptr && !text.empty()) {
    m_categories.selectAll();
  }
  if (m_providers.find(m_launcherProviderViewId) == nullptr) {
    m_launcherProviderViewId.clear();
  }

  const auto style = launcherListStyleFrom(m_config, contentScale(), panelCardOpacity());
  auto matches = m_providers.query({
      .text = text,
      .scopedProviderId = m_scopedProviderId,
      .viewProviderId = m_launcherProviderViewId,
      .browsing = m_browserMode,
      .iconSize = static_cast<int>(std::round(launcherGridIconSize(style))),
  });
  m_allResults = std::move(matches.results);
  m_showingProviderOverview = matches.overview;
  m_anyProviderLoading = matches.loading;
  const bool providerChanged = m_resultProviderId != matches.providerId;
  m_resultProviderId = std::move(matches.providerId);

  bool optionsChanged =
      m_browserMode && m_categories.updateProvider(std::move(matches.providerCategories), providerChanged);
  const bool hasPinned =
      launcher_pins::mark(m_allResults, m_config.config().shell.launcher.pinned, m_startMenuSidebar != nullptr);
  optionsChanged |= m_categories.update(matches.categories, matches.hasRecentlyUsed, hasPinned, defaultView());
  if (optionsChanged) {
    m_categoryFilterRebuildPending = true;
    PanelManager::instance().requestLayout();
  }

  if (std::exchange(m_applyDefaultViewPending, false) && m_browserMode && m_query.empty()) {
    m_categories.selectDefault(defaultView());
  }

  applyActiveCategory();
}

void LauncherPanel::rebuildCategoryFilter() {
  uiAssertNotRendering("LauncherPanel::rebuildCategoryFilter");
  m_categoryFilterRebuildPending = false;

  if (m_categoryFilter == nullptr) {
    rebuildLauncherNavigation();
    return;
  }

  const bool iconsOnly = m_config.config().shell.launcher.categoryIconsOnly;
  m_categoryFilter->reset(iconsOnly || m_resultProviderId == kEmojiProviderId, true);
  if (!m_browserMode) {
    for (std::size_t i = 0; i < m_categories.slots().size(); ++i) {
      m_categoryFilter->addOption(navigationItem(i), [this, i] { setActiveCategorySlot(i); });
    }
    m_categoryFilter->select(m_categories.selection().slot);
  } else if (const auto& options = m_categories.providerCategories(); !options.empty()) {
    m_categoryFilter->addOption({i18n::tr("launcher.categories.all"), "apps"}, [this] {
      setActiveProviderCategory(0);
    });
    for (std::size_t i = 0; i < options.size(); ++i) {
      m_categoryFilter->addOption(options[i], [this, i] { setActiveProviderCategory(i + 1); });
    }
    m_categoryFilter->select(m_categories.activeProviderOption());
  } else if (m_launcherNavigation != nullptr) {
    for (std::size_t i = 0; i < m_categories.categories().size(); ++i) {
      m_categoryFilter->addOption(m_categories.categories()[i], [this, i] { setActiveBrowserCategory(i); });
    }
    m_categoryFilter->select(m_categories.activeCategory().value_or(0));
  }
  setCategoryFilterVisible(true);
  rebuildLauncherNavigation();
  updateCategorySelectionChrome();
}

LauncherCategory LauncherPanel::navigationItem(std::size_t index) const {
  if (index == m_categories.slots().size()) {
    return {i18n::tr("launcher.browser.navigation.providers"), "sparkles"};
  }
  const auto& slot = m_categories.slots()[index];
  switch (slot.view) {
  case View::All:
    return {
        i18n::tr(
            m_startMenuSidebar != nullptr ? "launcher.browser.navigation.all-apps" : "launcher.browser.navigation.all"
        ),
        "apps"
    };
  case View::Pinned:
    return {i18n::tr("launcher.browser.navigation.pinned"), "pin-filled"};
  case View::RecentlyUsed:
    return {i18n::tr("launcher.browser.navigation.recent"), "history"};
  case View::Category:
    if (m_launcherNavigation == nullptr) {
      return m_categories.categories()[slot.categoryIndex];
    }
    return {i18n::tr("launcher.browser.navigation.categories"), "tag"};
  }
  std::unreachable();
}

void LauncherPanel::activateNavigationItem(std::size_t index) {
  if (index < m_categories.slots().size()) {
    setActiveCategorySlot(index);
  } else if (index == m_categories.slots().size()) {
    showProviderOverview();
  }
}

void LauncherPanel::rebuildLauncherNavigation() {
  uiAssertNotRendering("LauncherPanel::rebuildLauncherNavigation");
  auto* navigation = m_startMenuSidebar ? m_startMenuSidebar : m_launcherNavigation;
  if (navigation == nullptr) {
    return;
  }
  const bool sidebar = m_startMenuSidebar != nullptr;
  navigation->reset(
      sidebar ? m_config.config().shell.launcher.categoryIconsOnly
              : !m_config.config().shell.launcher.showNavigationLabels
  );
  for (std::size_t i = 0; i <= m_categories.slots().size(); ++i) {
    const bool divider = sidebar
        && (i == m_categories.slots().size()
            || (m_categories.slots()[i].view == View::Category && m_categories.slots()[i].categoryIndex == 0));
    navigation->addOption(
        navigationItem(i),
        [this, i] {
          activateNavigationItem(i);
          if (m_startMenuSidebar != nullptr) {
            PanelManager::instance().focusArea(m_input->inputArea());
          }
        },
        divider
    );
  }
}

LauncherCategories::View LauncherPanel::defaultView() const {
  if (m_startMenuSidebar != nullptr) {
    return View::Pinned;
  }
  switch (m_config.config().shell.launcher.defaultView) {
  case ShellConfig::LauncherDefaultView::Recent:
    return View::RecentlyUsed;
  case ShellConfig::LauncherDefaultView::Pinned:
    return View::Pinned;
  case ShellConfig::LauncherDefaultView::All:
    return View::All;
  case ShellConfig::LauncherDefaultView::Categories:
    return View::Category;
  }
  std::unreachable();
}

void LauncherPanel::setActiveCategorySlot(std::size_t slotIndex) {
  if (m_launcherProviderViewId == kSessionProviderId) {
    m_sessionReturnView.reset();
  }
  const bool leavingProvider = m_browserMode && (!m_query.empty() || !m_launcherProviderViewId.empty());
  const std::size_t previousSlotIndex = m_categories.selection().slot;
  if (leavingProvider) {
    setQuery("");
  }
  if (slotIndex >= m_categories.slots().size()) {
    return;
  }

  m_categories.selectSlot(slotIndex);
  if (!m_browserMode && m_categoryFilter != nullptr) {
    m_categoryFilter->select(slotIndex);
  }
  updateCategorySelectionChrome();
  if (m_browserMode && (leavingProvider || slotIndex != previousSlotIndex)) {
    m_resultsView.queueTransition(
        leavingProvider || slotIndex < previousSlotIndex ? LauncherResultsView::Transition::Backward
                                                         : LauncherResultsView::Transition::Forward
    );
  }
  applyActiveCategory();
}

void LauncherPanel::setActiveBrowserCategory(std::size_t categoryIndex) {
  if (!m_browserMode || categoryIndex >= m_categories.categories().size()) {
    return;
  }
  const std::size_t previousIndex = m_categories.activeCategory().value_or(categoryIndex);
  m_categories.selectCategory(categoryIndex);
  m_categoryFilter->select(categoryIndex);
  updateCategorySelectionChrome();
  queueSlide(previousIndex, categoryIndex);
  applyActiveCategory();
}

void LauncherPanel::queueSlide(std::size_t from, std::size_t to) {
  if (from != to) {
    m_resultsView.queueTransition(
        to < from ? LauncherResultsView::Transition::Backward : LauncherResultsView::Transition::Forward
    );
  }
}

void LauncherPanel::updateCategorySelectionChrome() {
  if (m_startMenuSidebar != nullptr && !m_categories.slots().empty()) {
    if (m_showingProviderOverview || (m_resultProviderId.empty() && m_query.empty())) {
      const std::size_t index = m_showingProviderOverview ? m_categories.slots().size() : m_categories.selection().slot;
      m_startMenuSidebar->select(index);
      m_startMenuHeading->setText(navigationItem(index).label);
    } else {
      m_startMenuSidebar->select(std::nullopt);
      const LauncherProvider* provider = m_providers.find(m_resultProviderId);
      m_startMenuHeading->setText(
          provider != nullptr ? provider->displayName() : i18n::tr("launcher.browser.sections.search-results")
      );
    }
  }
  if (m_launcherNavigation != nullptr && !m_categories.slots().empty()) {
    m_launcherNavigation->select(
        m_showingProviderOverview || !m_resultProviderId.empty() ? m_categories.slots().size()
                                                                 : m_categories.selection().slot
    );
  }
  if (m_launcherPowerButton != nullptr) {
    m_launcherPowerButton->setSelected(m_launcherProviderViewId == kSessionProviderId);
  }
  setCategoryFilterVisible(true);
}

void LauncherPanel::setActiveProviderCategory(std::size_t index) {
  if (index > m_categories.providerCategories().size()) {
    return;
  }
  const std::size_t previousIndex = m_categories.activeProviderOption();
  m_categoryFilter->select(index);
  m_categories.selectProviderOption(index);
  queueSlide(previousIndex, index);
  applyActiveCategory();
}

void LauncherPanel::updateLauncherOptionButtons() {
  const auto& launcher = m_config.config().shell.launcher;
  if (m_launcherUsageButton != nullptr) {
    const bool startMenuPins = showingStartMenuPins();
    const bool orderingAvailable = launcher.trackUsage
        && !m_showingProviderOverview
        && m_launcherProviderViewId.empty()
        && (!m_query.empty()
            || m_categories.selection().view == View::All
            || m_categories.selection().view == View::Category
            || startMenuPins);
    m_launcherUsageButton->setVisible(orderingAvailable);
    m_launcherUsageButton->setParticipatesInLayout(orderingAvailable);
    m_launcherUsageButton->setEnabled(orderingAvailable);
    m_launcherUsageButton->setSelected(false);
    if (!launcher.sortByUsage) {
      m_launcherUsageButton->setGlyph("sort-descending-small-big");
      m_launcherUsageButton->setTooltip(i18n::tr("launcher.browser.options.sort-by-frequency"));
    } else if (startMenuPins) {
      m_launcherUsageButton->setGlyph("list-numbers");
      m_launcherUsageButton->setTooltip(i18n::tr("launcher.browser.options.use-pin-order"));
    } else {
      m_launcherUsageButton->setGlyph("sort-ascending-letters");
      m_launcherUsageButton->setTooltip(i18n::tr("launcher.browser.options.use-default-order"));
    }
  }
  if (m_launcherGridButton != nullptr) {
    const bool available = m_resultsView.supportsGrid();
    m_launcherGridButton->setVisible(available);
    m_launcherGridButton->setParticipatesInLayout(available);
    m_launcherGridButton->setEnabled(available);
    m_launcherGridButton->setSelected(false);
    m_launcherGridButton->setGlyph(launcher.appGrid ? "list" : "layout-grid");
    m_launcherGridButton->setTooltip(
        i18n::tr(launcher.appGrid ? "launcher.browser.options.show-list" : "launcher.browser.options.show-grid")
    );
  }
}

void LauncherPanel::setCategoryFilterVisible(bool visible) {
  if (m_categoryFilter == nullptr) {
    return;
  }
  const bool categoriesEnabled = m_config.config().shell.launcher.categories;
  const bool show = m_browserMode ? visible
          && (!m_categories.providerCategories().empty()
              || (m_launcherNavigation != nullptr
                  && m_categories.selection().view == View::Category
                  && m_query.empty()
                  && m_launcherProviderViewId.empty()
                  && !m_categories.categories().empty()))
                                  : visible
          && !m_categories.slots().empty()
          && (!m_scopedProviderId.empty() || categoriesEnabled || m_forceCategoryFilterVisible);
  m_categoryFilter->setVisible(show);
  m_categoryFilter->setParticipatesInLayout(show);
  if (m_container != nullptr) {
    m_container->markLayoutDirty();
  }
}

void LauncherPanel::applyActiveCategory() {
  auto results = m_categories.filter(
      m_allResults,
      {
          .pinned = m_config.config().shell.launcher.pinned,
          .searching = !m_query.empty(),
          .scoped = !m_scopedProviderId.empty(),
          .singleProvider = !m_resultProviderId.empty(),
          .sortPinsByUsage = showingStartMenuPins() && shouldSortByUsage(),
      }
  );
  updateCategorySelectionChrome();
  const auto shown = presentation(results);
  m_resultsView.setResults(std::move(results), shown);
}

void LauncherPanel::activateSelected() {
  const LauncherResult* selected = m_resultsView.selected();
  if (selected == nullptr) {
    return;
  }

  const LauncherResult& result = *selected;
  if (auto prefix = LauncherProviders::overviewPrefix(result)) {
    *prefix += ' ';
    if (m_input != nullptr) {
      m_input->setValue(*prefix);
    }
    m_resultsView.scrollToTop();
    onInputChanged(*prefix);
    return;
  }

  activateResult(result);
}

void LauncherPanel::activateResult(const LauncherResult& result) {
  // Dispatch only to the provider that produced this result. Providers can use
  // overlapping id shapes, so probing every provider risks side effects.
  LauncherProvider* provider = m_providers.find(result.providerId);
  if (provider == nullptr || !provider->activate(result)) {
    return;
  }
  finishActivation(*provider, result.id, provider->supportsAutoPaste(), !result.desktopEntryPath.empty());
}

bool LauncherPanel::cycleCategories(int direction) {
  if (direction == 0) {
    return false;
  }

  const auto wrap = [direction](std::size_t index, std::size_t count) {
    const int size = static_cast<int>(count);
    return static_cast<std::size_t>(((static_cast<int>(index) + direction) % size + size) % size);
  };

  if (m_startMenuSidebar != nullptr && m_categories.providerCategories().empty()) {
    const std::size_t overview = m_categories.slots().size();
    activateNavigationItem(wrap(m_showingProviderOverview ? overview : m_categories.selection().slot, overview + 1));
    return true;
  }

  if (m_browserMode) {
    if (m_categoryFilter != nullptr && m_categoryFilter->visible()) {
      if (const auto& options = m_categories.providerCategories(); !options.empty()) {
        setActiveProviderCategory(wrap(m_categories.activeProviderOption(), options.size() + 1));
        return true;
      }
      const std::size_t count = m_categories.categories().size();
      if (m_categories.selection().view == View::Category && count >= 2) {
        setActiveBrowserCategory(wrap(m_categories.activeCategory().value_or(0), count));
        return true;
      }
      return false;
    }

    const auto slot = m_categories.slotOf(View::Category);
    if (!slot.has_value()) {
      return false;
    }
    setActiveCategorySlot(*slot);
    return true;
  }

  if (m_categoryFilter == nullptr || m_categories.slots().size() < 2) {
    return false;
  }
  if (!m_categoryFilter->visible()) {
    m_forceCategoryFilterVisible = true;
    setCategoryFilterVisible(true);
    return m_categoryFilter->visible();
  }
  setActiveCategorySlot(wrap(m_categories.selection().slot, m_categories.slots().size()));
  return true;
}

bool LauncherPanel::handleKeyEvent(std::uint32_t sym, std::uint32_t modifiers) {
  if (m_resultsView.navigate(sym, modifiers)) {
    return true;
  }

  // Validate+Shift opens the app context menu (Shift layered on the configured
  // Validate chord). Menu navigation uses the Up/Down/Validate/Cancel keybinds.
  if ((modifiers & KeyMod::Shift) != 0
      && KeybindMatcher::matches(KeybindAction::Validate, sym, modifiers & ~KeyMod::Shift)) {
    return m_resultsView.openSelectedMenu();
  }

  if (KeybindMatcher::matches(KeybindAction::Validate, sym, modifiers)) {
    activateSelected();
    return true;
  }

  return false;
}
