#pragma once

#include "launcher/launcher_provider.h"
#include "shell/launcher/launcher_app_menu.h"
#include "shell/launcher/launcher_avatar.h"
#include "shell/launcher/launcher_categories.h"
#include "shell/launcher/launcher_providers.h"
#include "shell/launcher/launcher_results_view.h"
#include "shell/panel/panel.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class AccountsService;
class Button;
class Flex;
class Input;
class Label;
class LauncherNavigation;
class Renderer;
class ConfigService;
class AsyncTextureCache;

class LauncherPanel : public Panel {
public:
  LauncherPanel(ConfigService& config, const AccountsService* accounts, AsyncTextureCache& asyncTextures);
  ~LauncherPanel() override;

  LauncherProviders& providers() noexcept { return m_providers; }
  // Restrict the next open to a single provider (stdin/dmenu session). When set,
  // onInputChanged queries only that provider and skips prefix routing/overview.
  // Cleared on close.
  void setScopedProvider(std::string_view providerId, std::string_view placeholder = {});

  void create() override;
  void onOpen(std::string_view context) override;
  void onClose() override;
  bool isContextActive(std::string_view context) const override { return m_openContext == context; }
  void onIconThemeChanged() override;

  // Re-gather the current query, preserving the selected result by identity. Does nothing while closed.
  void reapplyCurrentQuery();

  // Invoked after a terminal close when the activation copied text and the provider
  // supports auto-paste. The host schedules virtual-keyboard paste (clipboard path).
  void setCopiedActivationCallback(std::function<void()> callback) { m_onCopiedActivation = std::move(callback); }

  void setOnAppLaunchCallback(std::function<void()> callback) { m_onAppLaunch = std::move(callback); }

  float preferredWidth() const override;
  float preferredHeight() const override;
  bool fitsContentHeight() const noexcept override { return !m_scopedProviderId.empty(); }
  float measureContentHeight(Renderer& renderer, float contentWidth) override;
  LayerShellKeyboard keyboardMode() const override { return LayerShellKeyboard::Exclusive; }
  InputArea* initialFocusArea() const override;
  bool handleGlobalKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit, bool repeat) override;
  PanelPlacement panelPlacement() const noexcept override;
  bool ignorePointerEvent() const override;

private:
  struct BrowserViewState {
    LauncherCategories::Selection selection;
    std::string query;
    std::string providerViewId;
  };

  void onPanelCardOpacityChanged(float opacity) override;
  void doLayout(Renderer& renderer, float width, float height) override;
  void doUpdate(Renderer& renderer) override;
  void onInputChanged(const std::string& text);
  void setQuery(const std::string& query);
  void activateSelected();
  void activateResult(const LauncherResult& result);
  bool handleKeyEvent(std::uint32_t sym, std::uint32_t modifiers);
  bool cycleCategories(int direction);
  void
  finishActivation(const LauncherProvider& provider, const std::string& resultId, bool copied, bool appLaunch = false);
  void rebuildCategoryFilter();
  void rebuildLauncherNavigation();
  LauncherCategory navigationItem(std::size_t index) const;
  void activateNavigationItem(std::size_t index);
  LauncherCategories::View defaultView() const;
  void updateCategorySelectionChrome();
  void updateLauncherOptionButtons();
  void setCategoryFilterVisible(bool visible);
  void setActiveCategorySlot(std::size_t slotIndex);
  void setActiveBrowserCategory(std::size_t categoryIndex);
  void setActiveProviderCategory(std::size_t index);
  // Slides the results towards the option that was picked.
  void queueSlide(std::size_t from, std::size_t to);
  void applyActiveCategory();
  LauncherResultsView::Presentation presentation(const std::vector<LauncherResult>& results) const;
  bool showingStartMenuPins() const;
  bool shouldSortByUsage() const;
  void showProviderOverview();
  void showSessionActions();
  bool usesBrowserLayout() const;

  std::vector<LauncherResult> m_allResults;

  Flex* m_container = nullptr;
  Input* m_input = nullptr;
  LauncherNavigation* m_categoryFilter = nullptr;
  Flex* m_launcherToolbar = nullptr;
  LauncherNavigation* m_launcherNavigation = nullptr;
  LauncherNavigation* m_startMenuSidebar = nullptr;
  Label* m_startMenuHeading = nullptr;
  Button* m_launcherSettingsButton = nullptr;
  Button* m_launcherUsageButton = nullptr;
  Button* m_launcherGridButton = nullptr;
  Button* m_launcherPowerButton = nullptr;
  bool m_anyProviderLoading = false;

  std::string m_query;
  std::string m_openContext;
  std::string m_resultProviderId;
  std::string m_scopedProviderId;
  std::string m_scopedPlaceholder;
  std::size_t m_scopedResultCount = 0;
  LauncherCategories m_categories;
  bool m_categoryFilterRebuildPending = false;
  bool m_applyDefaultViewPending = false;
  // Temporary reveal when Simple layout has shell.launcher.categories disabled.
  bool m_forceCategoryFilterVisible = false;
  bool m_browserMode = false;
  bool m_showingProviderOverview = false;
  std::string m_launcherProviderViewId;
  std::optional<BrowserViewState> m_sessionReturnView;
  ConfigService& m_config;
  AsyncTextureCache& m_asyncTextures;
  LauncherAvatar m_avatar;
  LauncherProviders m_providers;
  LauncherAppMenu m_appMenu;
  LauncherResultsView m_resultsView;
  std::function<void()> m_onCopiedActivation;
  std::function<void()> m_onAppLaunch;
};
