#include "shell/launcher/launcher_results_view.h"

#include "config/config_service.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/ui_phase.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "render/animation/animation_manager.h"
#include "render/core/renderer.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/launcher/launcher_result_tiles.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/palette.h"
#include "ui/split_pane_focus.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

  constexpr std::size_t kRowOverscan = 3;
  constexpr float kMinTileWidth = 2 * Style::controlHeightLg + Style::spaceSm;
  constexpr float kWallpaperTileWidth = Style::controlHeightLg * 3 + Style::spaceMd;

} // namespace

LauncherResultsView::LauncherResultsView(const ConfigService& config, Callbacks callbacks)
    : m_config(config), m_callbacks(std::move(callbacks)) {}

LauncherResultsView::~LauncherResultsView() = default;

std::unique_ptr<Flex> LauncherResultsView::create(const Presentation& presentation) {
  m_presentation = presentation;
  const float scale = presentation.scale;
  const LauncherListStyle style = listStyle();
  const LauncherResultAdapter::Callbacks callbacks{
      .activate =
          [this](std::size_t index) {
            if (index < m_results.size()) {
              selectIndex(index);
              m_callbacks.activateSelected();
            }
          },
      .secondaryActivate =
          [this](std::size_t index, float anchorX, float anchorY) {
            if (index < m_results.size()) {
              (void)m_callbacks.openMenu(m_results[index], anchorX, anchorY);
            }
          },
      .reorder =
          [this](std::size_t source, std::size_t target) {
            if (source < m_results.size() && target < m_results.size()) {
              m_callbacks.reorderPinned(m_results[source].desktopEntryPath, m_results[target].desktopEntryPath);
            }
          },
  };
  m_listAdapter = std::make_unique<LauncherResultAdapter>(LauncherResultLayout::List, style, m_results, callbacks);
  m_gridAdapter = std::make_unique<LauncherResultAdapter>(LauncherResultLayout::Grid, style, m_results, callbacks);

  auto viewport = ui::column({
      .out = &m_viewport,
      .align = FlexAlign::Stretch,
      .fillWidth = true,
      .flexGrow = 1.0F,
  });

  viewport->addChild(
      ui::virtualGridView({
          .out = &m_grid,
          .contentScale = scale,
          .columns = 1,
          .minCellWidth = kMinTileWidth * scale,
          .cellHeight = launcherRowHeightEstimate(style),
          .squareCells = false,
          .columnGap = 0.0F,
          .rowGap = Style::spaceXs * scale,
          .overscanRows = kRowOverscan,
          .itemCursorShape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
          .adapter = m_listAdapter.get(),
          .flexGrow = 1.0F,
          .onSelectionChanged =
              [this](std::optional<std::size_t> idx) {
                if (idx.has_value() && *idx < m_results.size()) {
                  m_selectedIndex = *idx;
                }
              },
          .configure = [](VirtualGridView& grid) { grid.setFillWidth(true); },
      })
  );

  auto detailScroll = ui::scrollView({
      .out = &m_detailScroll,
      .contentScale = scale,
      .scrollbarVisible = true,
      .viewportPaddingV = Style::spaceSm * scale,
      .flexGrow = 1.0F,
      .visible = false,
      .participatesInLayout = false,
  });
  auto* detailContent = detailScroll->content();
  detailContent->setDirection(FlexDirection::Vertical);
  detailContent->setAlign(FlexAlign::Stretch);
  detailContent->setGap(Style::spaceSm * scale);
  detailContent->setPadding(0.0F, Style::spaceSm * scale);
  detailContent->addChild(
      ui::label({
          .out = &m_detailSubtitle,
          .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold},
          .color = colorSpecFromRole(ColorRole::Primary),
          .maxLines = 1,
          .ellipsize = TextEllipsize::End,
          .visible = false,
          .participatesInLayout = false,
      })
  );
  detailContent->addChild(
      ui::label({
          .out = &m_detailBody,
          .font = {.size = Style::fontSizeBody * scale},
          .color = colorSpecFromRole(ColorRole::OnSurface),
          .maxLines = 0,
          .flexGrow = 1.0F,
      })
  );
  viewport->addChild(std::move(detailScroll));

  viewport->addChild(
      ui::column(
          {.out = &m_empty,
           .align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .gap = Style::spaceMd * scale,
           .flexGrow = 1.0F,
           .visible = false,
           .participatesInLayout = false},
          ui::glyph(
              {.glyph = "search",
               .glyphSize = Style::controlHeightSm * scale,
               .color = colorSpecFromRole(ColorRole::Primary)}
          ),
          ui::label(
              {.out = &m_emptyLabel,
               .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold},
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
          )
      )
  );

  m_appIconColorizeConn = shellAppIconColorizationChanged().connect([this] {
    if (m_grid != nullptr) {
      syncLayout(nullptr);
      m_grid->notifyDataChanged();
    }
  });

  syncStyle();
  return viewport;
}

void LauncherResultsView::onClose() {
  m_results.clear();
  m_selectedIndex = 0;
  m_presentation = {};
  m_pendingTransition = Transition::None;
  m_transitionActive = false;
  m_transitionBaseX = 0.0F;
  m_usingGrid = false;
  m_rowHeight = 0.0F;

  if (m_grid != nullptr) {
    m_grid->setAdapter(nullptr);
  }
  m_listAdapter.reset();
  m_gridAdapter.reset();

  m_viewport = nullptr;
  m_grid = nullptr;
  m_detailScroll = nullptr;
  m_detailSubtitle = nullptr;
  m_detailBody = nullptr;
  m_empty = nullptr;
  m_emptyLabel = nullptr;
}

void LauncherResultsView::setResults(std::vector<LauncherResult> results, const Presentation& presentation) {
  if (presentation.wallpaper != m_presentation.wallpaper) {
    m_grid->setMinCellWidth((presentation.wallpaper ? kWallpaperTileWidth : kMinTileWidth) * presentation.scale);
  }
  m_results = std::move(results);
  m_presentation = presentation;
  m_selectedIndex = 0;
  refresh();
}

const LauncherResult* LauncherResultsView::selected() const {
  return m_selectedIndex < m_results.size() ? &m_results[m_selectedIndex] : nullptr;
}

void LauncherResultsView::select(std::string_view providerId, std::string_view id) {
  const auto it = std::ranges::find_if(m_results, [&](const LauncherResult& result) {
    return result.providerId == providerId && result.id == id;
  });
  if (it != m_results.end()) {
    m_selectedIndex = static_cast<std::size_t>(it - m_results.begin());
  }
  refresh();
}

bool LauncherResultsView::navigate(std::uint32_t sym, std::uint32_t modifiers) {
  const bool grid = m_usingGrid && m_grid != nullptr;
  const int columns = grid ? static_cast<int>(std::max<std::size_t>(1, m_grid->layoutColumnCount())) : 1;
  const int page = m_grid != nullptr ? static_cast<int>(m_grid->pageItemStride()) : 1;

  int delta = 0;
  if (KeySymbol::isPageUp(sym)) {
    delta = -page;
  } else if (KeySymbol::isPageDown(sym)) {
    delta = page;
  } else if (KeybindMatcher::matches(KeybindAction::Up, sym, modifiers)) {
    delta = -columns;
  } else if (KeybindMatcher::matches(KeybindAction::Down, sym, modifiers)) {
    delta = columns;
  } else if (grid && KeybindMatcher::matches(KeybindAction::Left, sym, modifiers)) {
    delta = -1;
  } else if (grid && KeybindMatcher::matches(KeybindAction::Right, sym, modifiers)) {
    delta = 1;
  } else {
    return false;
  }

  if (!m_results.empty()) {
    const int current = static_cast<int>(m_selectedIndex);
    const int next = std::clamp(current + delta, 0, static_cast<int>(m_results.size() - 1));
    if (next != current) {
      selectIndex(static_cast<std::size_t>(next));
    }
  }
  return true;
}

bool LauncherResultsView::openSelectedMenu() {
  const LauncherResult* result = selected();
  if (result == nullptr) {
    return false;
  }
  float anchorX = 0.0F;
  float anchorY = 0.0F;
  if (!m_grid->absoluteAnchorForIndex(m_selectedIndex, anchorX, anchorY)) {
    Node::absolutePosition(m_grid, anchorX, anchorY);
    anchorX += m_grid->width() * 0.5F;
    anchorY += m_grid->height() * 0.5F;
  }
  return m_callbacks.openMenu(*result, anchorX, anchorY);
}

void LauncherResultsView::scrollToTop() { m_grid->scrollView().setScrollOffset(0.0F); }

bool LauncherResultsView::supportsGrid() const {
  return m_styleInputs.showIcons && !showsDetail() && m_presentation.gridSupported;
}

bool LauncherResultsView::contains(const Node* node) const { return isNodeInSubtree(node, m_grid); }

float LauncherResultsView::width() const { return m_viewport->width(); }

float LauncherResultsView::height() const { return m_viewport->height(); }

float LauncherResultsView::listHeight(Renderer& renderer, std::size_t rows) const {
  const float gap = Style::spaceXs * m_presentation.scale;
  return static_cast<float>(rows) * (launcherRowHeight(renderer, listStyle()) + gap) - gap;
}

void LauncherResultsView::prepareLayout(Renderer& renderer, float availableWidth) {
  syncStyle();
  syncLayout(&renderer);
  if (m_usingGrid) {
    // Let a short row of actions share the full width. Browsing and searching
    // use a stable cell size even when just one match remains.
    const float rowWidth =
        (kMinTileWidth + Style::spaceSm) * m_presentation.scale * static_cast<float>(m_presentation.singleRowItems);
    m_grid->setColumns(rowWidth <= availableWidth ? m_presentation.singleRowItems : 0);
  }
}

bool LauncherResultsView::fitRows(Renderer& renderer) {
  const LauncherListStyle style = listStyle();
  float cellHeight = launcherRowHeight(renderer, style);
  if (m_usingGrid) {
    const auto columns = std::max<std::size_t>(1, m_grid->layoutColumnCount());
    const float viewportW = m_grid->scrollView().contentViewportWidth();
    const float gap = Style::spaceSm * m_presentation.scale;
    const float cellW = (viewportW - static_cast<float>(columns - 1) * gap) / static_cast<float>(columns);
    const float paddingH = Style::spaceSm * m_presentation.scale * 2.0F;
    const float wrapWidth = std::max(0.0F, cellW - paddingH);
    cellHeight = launcherAppGridCellHeight(renderer, style, wrapWidth);
  }
  const float gap = (m_usingGrid ? Style::spaceSm : Style::spaceXs) * m_presentation.scale;
  // Fit complete rows at the top of the viewport, including at fractional scales.
  const float viewportH = m_grid->scrollView().contentViewportHeight();
  const float rows = std::floor((viewportH + gap) / (cellHeight + gap));
  if (rows >= 1.0F) {
    cellHeight = (viewportH + gap) / rows - gap;
  }
  if (std::abs(cellHeight - m_rowHeight) < 0.5F) {
    return false;
  }

  m_rowHeight = cellHeight;
  m_grid->setCellHeight(cellHeight);
  return true;
}

LauncherListStyle LauncherResultsView::listStyle() const {
  LauncherListStyle style = launcherListStyleFrom(m_config, m_presentation.scale, m_presentation.cardOpacity);
  style.showPinMarker = m_presentation.showPinMarker;
  style.wallpaper = m_presentation.wallpaper;
  return style;
}

bool LauncherResultsView::showsDetail() const {
  return m_results.size() == 1 && m_results.front().presentation == "detail";
}

void LauncherResultsView::selectIndex(std::size_t index) {
  m_selectedIndex = index;
  m_grid->setSelectedIndex(index);
}

void LauncherResultsView::refresh() {
  uiAssertNotRendering("LauncherResultsView::refresh");
  syncLayout(nullptr);
  m_grid->notifyDataChanged();
  if (m_results.empty()) {
    m_grid->setSelectedIndex(std::nullopt);
    scrollToTop();
  } else {
    selectIndex(m_selectedIndex);
  }
  bindDetail();
  applyEmptyState();
  animateTransition();
}

void LauncherResultsView::syncStyle() {
  const auto& shell = m_config.config().shell;
  const StyleInputs inputs{
      .showIcons = shell.launcher.showIcons,
      .showAppOriginIndicator = shell.launcher.showAppOriginIndicator,
      .compact = shell.launcher.compact,
      .appGrid = shell.launcher.appGrid,
      .listItemBackground = shell.panel.listItemBackground,
  };
  if (inputs == m_styleInputs) {
    return;
  }
  m_styleInputs = inputs;
  m_rowHeight = 0.0F;
  syncLayout(nullptr);
  m_grid->notifyDataChanged();
}

void LauncherResultsView::syncLayout(Renderer* renderer) {
  const bool useGrid = m_config.config().shell.launcher.appGrid && !m_results.empty() && supportsGrid();
  const float scale = m_presentation.scale;
  const LauncherListStyle style = listStyle();
  m_grid->setScale(scale);
  m_listAdapter->setListStyle(style);
  m_gridAdapter->setListStyle(style);
  const bool listReorderEnabledChanged = m_listAdapter->setReorderEnabled(m_presentation.reorderable);
  const bool gridReorderEnabledChanged = m_gridAdapter->setReorderEnabled(m_presentation.reorderable);
  const bool reorderEnabledChanged = listReorderEnabledChanged || gridReorderEnabledChanged;
  if (renderer != nullptr) {
    m_listAdapter->setRenderer(renderer);
    m_gridAdapter->setRenderer(renderer);
  }

  const bool modeChanged = useGrid != m_usingGrid;
  m_usingGrid = useGrid;
  if (modeChanged) {
    m_rowHeight = 0.0F;
  }

  if (useGrid) {
    m_grid->setSquareCells(false);
    m_grid->setColumnGap(Style::spaceSm * scale);
    m_grid->setRowGap(Style::spaceSm * scale);
    m_grid->setCellHeight(m_rowHeight > 0.0F ? m_rowHeight : launcherAppGridCellHeightEstimate(style));
    if (modeChanged) {
      m_grid->setAdapter(m_gridAdapter.get());
    }
  } else {
    m_grid->setColumns(1);
    m_grid->setColumnGap(0.0F);
    m_grid->setRowGap(Style::spaceXs * scale);
    const float listCellHeight = m_rowHeight > 0.0F ? m_rowHeight
        : renderer != nullptr                       ? launcherRowHeight(*renderer, style)
                                                    : launcherRowHeightEstimate(style);
    m_grid->setCellHeight(listCellHeight);
    if (modeChanged) {
      m_grid->setAdapter(m_listAdapter.get());
    }
  }

  if (modeChanged || reorderEnabledChanged) {
    m_grid->notifyDataChanged();
  }
}

void LauncherResultsView::bindDetail() {
  if (!showsDetail()) {
    return;
  }

  const LauncherResult& result = m_results.front();
  const bool hasSubtitle = !result.subtitle.empty();
  m_detailSubtitle->setVisible(hasSubtitle);
  m_detailSubtitle->setParticipatesInLayout(hasSubtitle);
  m_detailSubtitle->setText(launcherSingleLine(result.subtitle));
  m_detailBody->setText(result.title.empty() ? result.id : result.title);
  m_detailScroll->setScrollOffset(0.0F);
}

void LauncherResultsView::applyEmptyState() {
  const bool empty = m_results.empty();
  const bool detail = showsDetail();
  m_grid->setVisible(!empty && !detail);
  m_grid->setParticipatesInLayout(!empty && !detail);
  m_detailScroll->setVisible(detail);
  m_detailScroll->setParticipatesInLayout(detail);
  m_empty->setVisible(empty);
  m_empty->setParticipatesInLayout(empty);
  if (!empty) {
    return;
  }
  switch (m_presentation.emptyState) {
  case EmptyState::TypeToSearch:
    m_emptyLabel->setText(i18n::tr("launcher.empty.type-to-search"));
    break;
  case EmptyState::Loading:
    m_emptyLabel->setText(i18n::tr("launcher.empty.loading"));
    break;
  case EmptyState::NoResults:
    m_emptyLabel->setText(i18n::tr("launcher.empty.no-results"));
    break;
  }
}

void LauncherResultsView::animateTransition() {
  const Transition transition = std::exchange(m_pendingTransition, Transition::None);
  if (transition == Transition::None) {
    return;
  }

  AnimationManager* animations = m_viewport->animationManager();
  if (animations == nullptr) {
    m_viewport->setOpacity(1.0F);
    m_viewport->setScale(1.0F);
    m_transitionActive = false;
    return;
  }

  animations->cancelForOwner(m_viewport);
  if (m_transitionActive) {
    m_viewport->setPosition(m_transitionBaseX, m_viewport->y());
  }
  constexpr float startOpacity = 0.78F;
  const auto duration = static_cast<float>(Style::animNormal);
  Flex* const viewport = m_viewport;
  const float visualDirection = transition == Transition::Forward ? 1.0F : -1.0F;
  const float direction = Style::rtl() ? -visualDirection : visualDirection;
  const float travel = std::min(viewport->width() * 0.12F, 72.0F * m_presentation.scale);
  m_transitionBaseX = viewport->x();
  m_transitionActive = true;
  viewport->setOpacity(startOpacity);
  viewport->setScale(1.0F);
  viewport->setPosition(m_transitionBaseX + direction * travel, viewport->y());
  animations->animate(
      0.0F, 1.0F, duration, Easing::EaseOutCubic,
      [this, viewport, direction, travel](float progress) {
        viewport->setOpacity(startOpacity + (1.0F - startOpacity) * progress);
        viewport->setPosition(m_transitionBaseX + direction * travel * (1.0F - progress), viewport->y());
      },
      [this, viewport] {
        viewport->setOpacity(1.0F);
        viewport->setScale(1.0F);
        viewport->setPosition(m_transitionBaseX, viewport->y());
        m_transitionActive = false;
      },
      viewport
  );
}
