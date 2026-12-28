#include "app/page/toolbar_controller.h"

#include "app/page/location_bar_controller.h"
#include "app/page/menu_controller.h"
#include "app/page/operations_controller.h"
#include "app/page/page_context.h"
#include "app/page/sidebar_controller.h"
#include "app/page/view_controller.h"
#include "app/workspace_layout.h"
#include "browser/browser_controller.h"
#include "config/settings.h"
#include "config/view_preference_writer.h"
#include "i18n/i18n.h"
#include "render/scene/input_area.h"
#include "ui/browser/action_shortcuts.h"
#include "ui/builders.h"
#include "ui/style.h"

#include <format>
#include <linux/input-event-codes.h>
#include <string>
#include <utility>
#include <vector>

namespace {
  // Hosts one child at its own size and catches the clicks the child leaves, including those on disabled buttons,
  // whose own input is off.
  class FallbackClickArea final : public InputArea {
  protected:
    LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
      return children().front()->measure(renderer, constraints);
    }
    void doArrange(Renderer& renderer, const LayoutRect& rect) override {
      setPosition(rect.x, rect.y);
      setSize(rect.width, rect.height);
      children().front()->arrange(renderer, {0.0F, 0.0F, rect.width, rect.height});
    }
  };
} // namespace

ToolbarController::ToolbarController(
    PageContext& page, SidebarController& sidebar, LocationBarController& locationBar, OperationsController& operations,
    MenuController& menus, luciole::ViewPreferenceWriter& preferences
)
    : m_page(page), m_sidebar(sidebar), m_locationBar(locationBar), m_operations(operations), m_menus(menus),
      m_preferences(preferences) {}

std::unique_ptr<Flex> ToolbarController::build() {
  auto clicks = std::make_unique<FallbackClickArea>();
  clicks->setFlexGrow(1.0F);
  clicks->addChild(ui::row({.out = &m_content, .align = FlexAlign::Center, .gap = Style::spaceSm}));
  // A file picker has no menus.
  if (!m_page.choosing()) {
    clicks->setAcceptedButtons(InputArea::buttonMask(BTN_RIGHT));
    clicks->setOnPress([this](const InputArea::PointerData& data) {
      if (data.pressed) {
        openMenuAt(data.sceneX, data.sceneY);
      }
    });
  }
  // Hidden until the window takes it, so a pane that was never active (a restored split) shows no stray copy.
  auto toolbar = ui::row(
      {.out = &m_root,
       .align = FlexAlign::Center,
       .paddingV = (kNavigationToolbarHeight - Style::controlHeight) * 0.5F,
       .paddingH = kWorkspaceInset,
       .visible = false},
      std::move(clicks)
  );
  // In ToolbarItem order; arrange() places them in the saved order.
  std::array<std::unique_ptr<Node>, luciole::kToolbarItemCount> items{
      m_sidebar.buildToggle(),
      ui::button(
          {.out = &m_back,
           .glyph = "arrow-left",
           .glyphSize = Style::baseGlyphSize,
           .variant = ButtonVariant::Ghost,
           .tooltip = luciole::shortcutTooltip(i18n::tr("common.back"), luciole::BrowserAction::Back),
           .onClick = [this] { m_page.dispatchAction(luciole::BrowserAction::Back); }}
      ),
      ui::button(
          {.out = &m_forward,
           .glyph = "arrow-right",
           .glyphSize = Style::baseGlyphSize,
           .variant = ButtonVariant::Ghost,
           .tooltip = luciole::shortcutTooltip(i18n::tr("common.forward"), luciole::BrowserAction::Forward),
           .onClick = [this] { m_page.dispatchAction(luciole::BrowserAction::Forward); }}
      ),
      ui::button(
          {.out = &m_up,
           .glyph = "arrow-up",
           .glyphSize = Style::baseGlyphSize,
           .variant = ButtonVariant::Ghost,
           .tooltip = luciole::shortcutTooltip(i18n::tr("view.menu.parent-folder"), luciole::BrowserAction::Up),
           .onClick = [this] { m_page.dispatchAction(luciole::BrowserAction::Up); }}
      ),
      m_locationBar.buildLocationArea(),
      m_locationBar.buildSearchArea(),
      ui::button(
          {.out = &m_newFolderButton,
           .glyph = "folder-plus",
           .glyphSize = Style::baseGlyphSize,
           .variant = ButtonVariant::Ghost,
           .tooltip = luciole::shortcutTooltip(i18n::tr("view.menu.new-folder"), luciole::BrowserAction::CreateFolder),
           .visible = m_page.choosing(),
           .participatesInLayout = m_page.choosing(),
           .onClick = [this] { m_page.dispatchAction(luciole::BrowserAction::CreateFolder); }}
      ),
      ui::button(
          {.out = &m_emptyTrashButton,
           .glyph = "trash-x",
           .glyphSize = Style::baseGlyphSize,
           .variant = ButtonVariant::Ghost,
           .visible = false,
           .participatesInLayout = false,
           .onClick = [this] { m_page.dispatchAction(luciole::BrowserAction::EmptyTrash); }}
      ),
      ui::button(
          {.out = &m_sortButton,
           .glyph = "arrows-sort",
           .glyphSize = Style::baseGlyphSize,
           .variant = ButtonVariant::Ghost,
           .tooltip = i18n::tr("view.sort.title"),
           .onClick = [this] { m_menus.openSortMenu(sceneRect(*m_sortButton)); }}
      ),
      ui::segmented(
          {.out = &m_viewSwitch,
           .options =
               std::vector<ui::SegmentedOption>{
                   {.label = "",
                    .glyph = "layout-grid",
                    .tooltip = luciole::shortcutTooltip(i18n::tr("view.mode.grid"), luciole::BrowserAction::Grid)},
                   {.label = "",
                    .glyph = "list",
                    .tooltip = luciole::shortcutTooltip(i18n::tr("view.mode.list"), luciole::BrowserAction::List)},
                   {.label = "",
                    .glyph = "columns-3",
                    .tooltip = luciole::shortcutTooltip(i18n::tr("view.mode.column"), luciole::BrowserAction::Miller)}
               },
           .selectedIndex = m_page.view().mode() == luciole::ViewMode::Grid ? 0U
               : m_page.view().mode() == luciole::ViewMode::List            ? 1U
                                                                            : 2U,
           // The segments are glyph-only, so the font size is the glyph size.
           .fontSize = Style::baseGlyphSize,
           .compact = true,
           .onChange =
               [this](std::size_t index) {
                 m_page.dispatchAction(
                     index == 0       ? luciole::BrowserAction::Grid
                         : index == 1 ? luciole::BrowserAction::List
                                      : luciole::BrowserAction::Miller
                 );
               }}
      ),
      m_operations.buildButton(),
      ui::button(
          {.out = &m_menuButton,
           .glyph = "dots-vertical",
           .glyphSize = Style::baseGlyphSize,
           .variant = ButtonVariant::Ghost,
           .visible = !m_page.choosing(),
           .onClick = [this] { m_menus.openMenu(); }}
      )
  };
  for (std::size_t index = 0; index < items.size(); ++index) {
    m_items[index] = m_content->addChild(std::move(items[index]));
  }
  arrange();
  showButtons();
  return toolbar;
}

void ToolbarController::applySettings(const luciole::BrowserSettings& before) {
  if (m_root == nullptr) {
    return;
  }
  const auto& settings = m_page.settings();
  if (before.toolbarOrder != settings.toolbarOrder) {
    arrange();
  }
  if (before.showSearchField && !settings.showSearchField) {
    m_locationBar.hideUnusedSearch();
  }
  showButtons();
}

void ToolbarController::sync(bool folderSort) {
  const auto& model = m_page.browser().model();
  const auto& snapshot = model.snapshot();
  const auto& sort = model.sort();
  const auto field = i18n::tr(luciole::sortFieldLabelKey(sort.field));
  const bool byDate = sort.field == luciole::SortField::Modified
      || sort.field == luciole::SortField::Accessed
      || sort.field == luciole::SortField::Created;
  const std::string direction = byDate
      ? (sort.descending ? i18n::tr("view.sort.newest-first") : i18n::tr("view.sort.oldest-first"))
      : sort.field == luciole::SortField::Size
      ? (sort.descending ? i18n::tr("view.sort.largest-first") : i18n::tr("view.sort.smallest-first"))
      : (sort.descending ? i18n::tr("view.sort.z-to-a") : i18n::tr("view.sort.a-to-z"));
  std::string viewOptions = i18n::tr("view.options.tooltip", "field", field, "direction", direction);
  if (sort.directoriesFirst) {
    viewOptions += " · " + i18n::tr("view.sort.folders-first");
  }
  if (sort.hiddenLast) {
    viewOptions += " · " + i18n::tr("view.sort.hidden-last");
  }
  if (folderSort) {
    viewOptions += " · " + i18n::tr("view.menu.this-folder");
  }
  m_menuButton->setTooltip(std::move(viewOptions));
  const bool grid = m_page.view().mode() == luciole::ViewMode::Grid;
  m_viewSwitch->setSelectedIndex(grid ? 0 : m_page.view().mode() == luciole::ViewMode::List ? 1 : 2);
  const auto request = m_page.actionRequest(false);
  for (const auto& [button, action] : std::array{
           std::pair{m_back, luciole::BrowserAction::Back}, std::pair{m_forward, luciole::BrowserAction::Forward},
           std::pair{m_up, luciole::BrowserAction::Up},
           std::pair{m_newFolderButton, luciole::BrowserAction::CreateFolder}
       }) {
    const auto state = m_page.actionState(action, request);
    button->setEnabled(state.enabled);
    const auto& definition = luciole::ActionRegistry::definition(action);
    const auto shortcut = luciole::actionShortcutLabel(action);
    std::string tooltip = i18n::tr(definition.labelKey);
    if (!shortcut.empty()) {
      tooltip += std::format(" ({})", shortcut);
    }
    if (!state.enabled) {
      tooltip += "\n" + i18n::tr(state.reasonKey);
    }
    button->setTooltip(std::move(tooltip));
  }
  m_viewSwitch->setOptionTooltip(0, luciole::shortcutTooltip(i18n::tr("view.mode.grid"), luciole::BrowserAction::Grid));
  m_viewSwitch->setOptionTooltip(1, luciole::shortcutTooltip(i18n::tr("view.mode.list"), luciole::BrowserAction::List));
  m_viewSwitch->setOptionTooltip(
      2, luciole::shortcutTooltip(i18n::tr("view.mode.column"), luciole::BrowserAction::Miller)
  );
  const bool showEmptyTrash = !m_page.choosing() && snapshot.location && snapshot.location->isTrash();
  m_emptyTrashButton->setVisible(showEmptyTrash);
  m_emptyTrashButton->setParticipatesInLayout(showEmptyTrash);
  const auto emptyTrashState = m_page.actionState(luciole::BrowserAction::EmptyTrash, request);
  const std::string emptyTrashLabel =
      i18n::tr(luciole::ActionRegistry::definition(luciole::BrowserAction::EmptyTrash).labelKey);
  m_emptyTrashButton->setEnabled(emptyTrashState.enabled);
  m_emptyTrashButton->setTooltip(
      emptyTrashState.enabled ? emptyTrashLabel : emptyTrashLabel + "\n" + i18n::tr(emptyTrashState.reasonKey)
  );
}

LayoutRect ToolbarController::menuAnchor() const { return sceneRect(*m_menuButton); }

bool ToolbarController::itemShown(luciole::ToolbarItem item) const {
  return m_items[static_cast<std::size_t>(item)]->visible();
}

void ToolbarController::arrange() {
  std::array<std::unique_ptr<Node>, luciole::kToolbarItemCount> items;
  for (std::size_t index = 0; index < items.size(); ++index) {
    items[index] = m_items[index]->parent()->removeChild(m_items[index]);
  }
  while (!m_content->children().empty()) {
    (void)m_content->removeChild(m_content->children().back().get());
  }
  // Neighbouring buttons share a tight group; the location and search fields stand alone.
  Flex* group = nullptr;
  for (const auto item : m_page.settings().toolbarOrder) {
    auto node = std::move(items[static_cast<std::size_t>(item)]);
    if (item == luciole::ToolbarItem::Location || item == luciole::ToolbarItem::Search) {
      group = nullptr;
      m_content->addChild(std::move(node));
      continue;
    }
    if (group == nullptr) {
      m_content->addChild(ui::row({.out = &group, .align = FlexAlign::Center, .gap = Style::spaceXs}));
    }
    group->addChild(std::move(node));
  }
}

void ToolbarController::showButtons() {
  for (const auto& [node, show] : std::array<std::pair<Node*, bool>, 4>{
           {{m_up, m_page.settings().showParentButton},
            {m_newFolderButton, m_page.choosing() || m_page.settings().showNewFolderButton},
            {m_sortButton, m_page.settings().showSortButton},
            {m_viewSwitch, m_page.settings().showViewSwitch}}
       }) {
    node->setVisible(show);
    node->setParticipatesInLayout(show);
  }
  m_locationBar.syncSearchVisibility();
}

void ToolbarController::openMenuAt(float sceneX, float sceneY) {
  for (const auto item : luciole::kDefaultToolbarOrder) {
    auto* node = m_items[static_cast<std::size_t>(item)];
    if (node->visible() && node->containsScenePoint(sceneX, sceneY)) {
      openMenu({sceneX, sceneY, 1.0F, 1.0F}, item);
      return;
    }
  }
}

void ToolbarController::openMenu(const LayoutRect& anchor, luciole::ToolbarItem item) {
  using luciole::ToolbarItem;
  using P = luciole::BrowserPreference;
  constexpr int kMoveLeft = 1, kMoveRight = 2, kResetOrder = 3, kFirstToggle = 10;
  const auto& settings = m_page.settings();
  const int left = Style::rtl() ? 1 : -1;
  const auto moved = [this, &settings, item](int direction) {
    return luciole::moveToolbarItem(settings.toolbarOrder, item, direction, [this](ToolbarItem candidate) {
      return itemShown(candidate);
    });
  };
  // The items Settings can hide, each with its Settings label key and the preference that shows it.
  const std::array<std::pair<std::string_view, luciole::PreferenceKey<bool>>, 6> toggles{
      {{"actions.menu.sidebar-button", P::ShowSidebarButton},
       {"actions.menu.parent-folder-button", P::ShowParentButton},
       {"actions.menu.search-field", P::ShowSearchField},
       {"actions.menu.new-folder-button", P::ShowNewFolderButton},
       {"actions.menu.sort-button", P::ShowSortButton},
       {"actions.menu.view-switch", P::ShowViewSwitch}}
  };
  std::vector<ContextMenuControlEntry> entries{
      {.id = kMoveLeft,
       .label = i18n::tr("actions.menu.move-left"),
       .enabled = moved(left).has_value(),
       .glyph = "arrow-left"},
      {.id = kMoveRight,
       .label = i18n::tr("actions.menu.move-right"),
       .enabled = moved(-left).has_value(),
       .glyph = "arrow-right"},
      {.label = "", .separator = true}
  };
  for (std::size_t index = 0; index < toggles.size(); ++index) {
    const auto& [labelKey, key] = toggles[index];
    entries.push_back(
        {.id = kFirstToggle + static_cast<int>(index),
         .label = i18n::tr(labelKey),
         .checkmark = true,
         .toggleState = luciole::preferenceValue(settings, key) ? 1 : 0}
    );
  }
  entries.push_back({.label = "", .separator = true});
  entries.push_back(
      {.id = kResetOrder,
       .label = i18n::tr("actions.menu.reset-button-order"),
       .enabled = settings.toolbarOrder != luciole::kDefaultToolbarOrder,
       .glyph = "refresh"}
  );
  m_menus.showContextMenu(
      std::move(entries),
      [this, toggles, moved, left](int id) {
        if (id == kMoveLeft || id == kMoveRight) {
          if (const auto order = moved(id == kMoveLeft ? left : -left)) {
            m_preferences.submit({{P::ToolbarOrder, *order}});
          }
        } else if (id == kResetOrder) {
          m_preferences.submit({{P::ToolbarOrder, luciole::kDefaultToolbarOrder}});
        } else if (id >= kFirstToggle && id < kFirstToggle + static_cast<int>(toggles.size())) {
          const auto key = toggles[static_cast<std::size_t>(id - kFirstToggle)].second;
          m_preferences.submit({{key, !luciole::preferenceValue(m_page.settings(), key)}});
        }
      },
      anchor
  );
}

Node& ToolbarController::upButton() { return *m_up; }
