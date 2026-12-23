#pragma once

#include "launcher/launcher_provider.h"
#include "ui/signal.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class ConfigService;
class Flex;
class Label;
class LauncherResultAdapter;
class Node;
class Renderer;
class ScrollView;
class VirtualGridView;
struct LauncherListStyle;

// Shows the results of the current view as a list, a grid, one detailed text or an empty state, and owns the
// selection among them.
class LauncherResultsView {
public:
  struct Callbacks {
    // The clicked result is already selected.
    std::function<void()> activateSelected;
    std::function<bool(const LauncherResult& result, float anchorX, float anchorY)> openMenu;
    // Desktop entry paths of two pinned applications.
    std::function<void(std::string_view source, std::string_view target)> reorderPinned;
  };

  enum class EmptyState : std::uint8_t { TypeToSearch, Loading, NoResults };
  enum class Transition : std::uint8_t { None, Forward, Backward };

  // How the current query and category want their results drawn.
  struct Presentation {
    float scale = 1.0F;
    float cardOpacity = 1.0F;
    bool gridSupported = false;
    bool wallpaper = false;
    bool reorderable = false;
    bool showPinMarker = true;
    // Spreads this many grid tiles over the full width when they fit in one row. 0 keeps a stable tile size.
    std::size_t singleRowItems = 0;
    EmptyState emptyState = EmptyState::TypeToSearch;
  };

  LauncherResultsView(const ConfigService& config, Callbacks callbacks);
  ~LauncherResultsView();

  std::unique_ptr<Flex> create(const Presentation& presentation);
  // The scene is about to be destroyed.
  void onClose();

  // Shows new results with the first one selected.
  void setResults(std::vector<LauncherResult> results, const Presentation& presentation);
  // Follows changes that arrive without new results. The next layout draws them.
  void setPresentation(const Presentation& presentation) { m_presentation = presentation; }
  // Plays with the next results.
  void queueTransition(Transition transition) { m_pendingTransition = transition; }

  const std::vector<LauncherResult>& results() const noexcept { return m_results; }
  const LauncherResult* selected() const;
  void select(std::string_view providerId, std::string_view id);
  // Moves the selection when the key is a navigation key.
  bool navigate(std::uint32_t sym, std::uint32_t modifiers);
  // Returns false when the selected result has no menu.
  [[nodiscard]] bool openSelectedMenu();
  void scrollToTop();

  bool supportsGrid() const;
  bool contains(const Node* node) const;
  float width() const;
  float height() const;
  float listHeight(Renderer& renderer, std::size_t rows) const;

  void prepareLayout(Renderer& renderer, float availableWidth);
  // Fits whole rows into the laid out viewport. Returns true when another layout is needed.
  bool fitRows(Renderer& renderer);

private:
  struct StyleInputs {
    bool showIcons = true;
    bool showAppOriginIndicator = true;
    bool compact = false;
    bool appGrid = false;
    bool listItemBackground = false;
    bool operator==(const StyleInputs&) const = default;
  };

  LauncherListStyle listStyle() const;
  bool showsDetail() const;
  void selectIndex(std::size_t index);
  void refresh();
  void syncStyle();
  void syncLayout(Renderer* renderer);
  void bindDetail();
  void applyEmptyState();
  void animateTransition();

  const ConfigService& m_config;
  Callbacks m_callbacks;
  Presentation m_presentation;
  std::vector<LauncherResult> m_results;
  std::size_t m_selectedIndex = 0;

  Flex* m_viewport = nullptr;
  VirtualGridView* m_grid = nullptr;
  ScrollView* m_detailScroll = nullptr;
  Label* m_detailSubtitle = nullptr;
  Label* m_detailBody = nullptr;
  Flex* m_empty = nullptr;
  Label* m_emptyLabel = nullptr;
  std::unique_ptr<LauncherResultAdapter> m_listAdapter;
  std::unique_ptr<LauncherResultAdapter> m_gridAdapter;

  StyleInputs m_styleInputs;
  bool m_usingGrid = false;
  float m_rowHeight = 0.0F;
  Transition m_pendingTransition = Transition::None;
  bool m_transitionActive = false;
  float m_transitionBaseX = 0.0F;
  Signal<>::ScopedConnection m_appIconColorizeConn;
};
