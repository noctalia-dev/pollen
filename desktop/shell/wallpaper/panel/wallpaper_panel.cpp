#include "shell/wallpaper/panel/wallpaper_panel.h"

#include "config/config_service.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "core/random.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "shell/dialogs/color_picker_dialog.h"
#include "shell/panel/panel_manager.h"
#include "shell/wallpaper/panel/wallpaper_mosaic.h"
#include "shell/wallpaper/panel/wallpaper_tile.h"
#include "shell/wallpaper/wallpaper_paths.h"
#include "theme/theme_service.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/style.h"
#include "util/file_utils.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <array>
#include <random>
#include <string_view>
#include <utility>

namespace {
  constexpr Logger kLog("wallpaper-picker");
  constexpr float kTileMinWidth = Style::controlHeightLg * 4;
  constexpr float kTileHeight = kTileMinWidth * 2 / 3;

  struct SortOption {
    std::string_view key;
    const char* label;
  };
  constexpr SortOption kSorts[] = {
      {"name_asc", "wallpaper.panel.sort-name-asc"},   {"name_desc", "wallpaper.panel.sort-name-desc"},
      {"date_desc", "wallpaper.panel.sort-date-desc"}, {"date_asc", "wallpaper.panel.sort-date-asc"},
      {"random", "wallpaper.panel.sort-random"},
  };
} // namespace

WallpaperPicker::WallpaperPicker(
    WaylandConnection* wayland, ConfigService* config, ThumbnailService* thumbnails, WallpaperScanner* scanner,
    pollen::desktop::theme::ThemeService* themeService
)
    : m_wayland(wayland), m_config(config), m_thumbnails(thumbnails), m_scanner(scanner), m_themeService(themeService) {
}

std::unique_ptr<Flex> WallpaperPicker::createHeaderActions() {
  auto actions = ui::row({.align = FlexAlign::Center, .gap = scaled(Style::spaceSm)});
  m_connector.clear();
  auto displays = allMonitorConnectors();
  if (displays.size() > 1) {
    displays.insert(displays.begin(), i18n::tr("wallpaper.panel.all-monitors"));
    actions->addChild(
        ui::select(
            {.options = std::move(displays),
             .selectedIndex = 0,
             .fontSize = scaled(Style::fontSizeBody),
             .controlHeight = scaled(Style::controlHeightSm),
             .surfaceOpacity = panelCardOpacity(),
             .width = scaled(Style::fontSizeBody * 11),
             .onSelectionChanged = [this](std::size_t idx, std::string_view connector) {
               m_connector = idx ? std::string(connector) : std::string{};
               restoreFolder();
             }}
        )
    );
  }
  actions->addChild(
      ui::button(
          {.out = &m_color,
           .text = i18n::tr("wallpaper.panel.choose-color"),
           .glyph = "color-picker",
           .font = TextFont{.size = scaled(Style::fontSizeBody)},
           .glyphSize = scaled(Style::baseGlyphSize),
           .controlHeight = scaled(Style::controlHeightSm),
           .variant = ButtonVariant::Ghost,
           .onClick = [this] { applyColorWallpaper(); }}
      )
  );
  actions->addChild(
      ui::button(
          {.glyph = "adjustments-horizontal",
           .glyphSize = scaled(control_center::kActionGlyphSize),
           .controlHeight = scaled(Style::controlHeightSm),
           .variant = ButtonVariant::Ghost,
           .tooltip = i18n::tr("wallpaper.panel.options"),
           .onClick = [this] {
             m_options->setVisible(!m_options->visible());
             PanelManager::instance().refresh();
           }}
      )
  );
  return actions;
}

std::unique_ptr<Flex> WallpaperPicker::createOptions() {
  std::vector<std::string> sorts;
  const auto saved = m_config ? m_config->stateString("wallpaper_panel", "sort").value_or("") : "";
  m_sort = 0;
  for (const auto& option : kSorts) {
    if (option.key == saved) {
      m_sort = sorts.size();
    }
    sorts.push_back(i18n::tr(option.label));
  }
  std::vector<std::string> fills;
  std::size_t fill = 0;
  for (const auto& option : kWallpaperFillModes) {
    if (m_config && option.value == m_config->config().wallpaper.fillMode) {
      fill = fills.size();
    }
    fills.emplace_back(i18n::tr(option.labelKey));
  }
  return ui::row(
      {.out = &m_options, .align = FlexAlign::Center, .gap = scaled(Style::spaceMd), .visible = false},
      ui::select(
          {.options = std::move(sorts),
           .selectedIndex = m_sort,
           .fontSize = scaled(Style::fontSizeBody),
           .controlHeight = scaled(Style::controlHeight),
           .surfaceOpacity = panelCardOpacity(),
           .flexGrow = 1.0F,
           .onSelectionChanged =
               [this](std::size_t index, std::string_view) {
                 m_sort = index;
                 if (m_config) {
                   m_config->setStateString("wallpaper_panel", "sort", kSorts[index].key);
                 }
                 updateEntries();
               }}
      ),
      ui::select(
          {.options = std::move(fills),
           .selectedIndex = fill,
           .fontSize = scaled(Style::fontSizeBody),
           .controlHeight = scaled(Style::controlHeight),
           .surfaceOpacity = panelCardOpacity(),
           .flexGrow = 1.0F,
           .onSelectionChanged =
               [this](std::size_t index, std::string_view) {
                 if (m_config) {
                   (void)m_config->setOverride({"wallpaper", "fill_mode"}, std::string{kWallpaperFillModes[index].key});
                 }
               }}
      ),
      ui::label({.text = i18n::tr("wallpaper.panel.flatten"), .font = {.size = scaled(Style::fontSizeBody)}}),
      ui::toggle({.checked = m_flatten, .onChange = [this](bool checked) {
                    m_flatten = checked;
                    if (m_config) {
                      m_config->setStateBool("wallpaper_panel", "flatten", checked);
                    }
                    scan();
                  }})
  );
}

std::unique_ptr<Flex> WallpaperPicker::createToolbar() {
  auto toolbar = ui::row({.align = FlexAlign::Center, .gap = scaled(Style::spaceSm)});
  auto folder = ui::row(
      {.align = FlexAlign::Center, .gap = scaled(Style::spaceSm)},
      ui::button(
          {.out = &m_up,
           .glyph = "arrow-up",
           .glyphSize = scaled(Style::baseGlyphSize),
           .controlHeight = scaled(Style::controlHeight),
           .variant = ButtonVariant::Ghost,
           .tooltip = i18n::tr("wallpaper.panel.navigate-up"),
           .onClick =
               [this] {
                 if (m_navStack.size() > 1) {
                   m_navStack.pop_back();
                   scan();
                 }
               }}
      ),
      ui::button(
          {.out = &m_folder,
           .glyph = "folder",
           .font = TextFont{.size = scaled(Style::fontSizeBody)},
           .glyphSize = scaled(control_center::kActionGlyphSize),
           .controlHeight = scaled(Style::controlHeight),
           .variant = ButtonVariant::Ghost,
           .tooltip = i18n::tr("wallpaper.panel.choose-folder"),
           .maxWidth = scaled(Style::fontSizeBody * 17),
           .onClick = [this] { openFolder(); }}
      ),
      ui::button(
          {.glyph = "refresh",
           .glyphSize = scaled(Style::baseGlyphSize),
           .controlHeight = scaled(Style::controlHeight),
           .variant = ButtonVariant::Ghost,
           .tooltip = i18n::tr("wallpaper.panel.refresh"),
           .onClick = [this] {
             if (m_scanner) {
               m_scanner->invalidate();
             }
             scan();
           }}
      )
  );
  toolbar->addChild(std::move(folder));
  toolbar->addChild(
      ui::input(
          {.out = &m_filter,
           .placeholder = i18n::tr("wallpaper.panel.filter-placeholder"),
           .font = TextFont{.size = scaled(Style::fontSizeBody)},
           .controlHeight = scaled(Style::controlHeight),
           .clearButtonEnabled = true,
           .surfaceOpacity = panelCardOpacity(),
           .flexGrow = m_fullscreen ? 0.0F : 1.0F,
           .onChange = [this](const std::string&) { updateEntries(true); }}
      )
  );
  if (m_fullscreen) {
    toolbar->addChild(createHeaderActions());
    toolbar->addChild(
        ui::button(
            {.glyph = "x",
             .glyphSize = scaled(Style::baseGlyphSize),
             .controlHeight = scaled(Style::controlHeight),
             .variant = ButtonVariant::Ghost,
             .tooltip = i18n::tr("wallpaper.panel.close"),
             .onClick = [] { PanelManager::instance().closePanel(); }}
        )
    );
  }
  return toolbar;
}

std::unique_ptr<Flex> WallpaperPicker::create() {
  m_showNames = !m_config || m_config->config().shell.panel.wallpaperShowNames;
  m_flatten = m_config && m_config->stateBool("wallpaper_panel", "flatten").value_or(false);
  auto root = ui::column({.out = &m_root, .align = FlexAlign::Stretch, .gap = scaled(Style::spaceMd)});
  if (m_fullscreen) {
    root->setFill(colorSpecFromRole(ColorRole::Surface, 0.62F));
    auto controls = ui::column(
        {.align = FlexAlign::Stretch,
         .gap = scaled(Style::spaceSm),
         .paddingV = scaled(Style::spaceSm),
         .paddingH = scaled(Style::spaceMd),
         .fill = colorSpecFromRole(ColorRole::Surface, 0.94F),
         .styleRadius = Style::radiusXl,
         .styleRadiusScale = contentScale(),
         .border = colorSpecFromRole(ColorRole::OutlineVariant),
         .borderWidth = scaled(Style::borderWidth)},
        createToolbar(), createOptions()
    );
    root->addChild(ui::row({.align = FlexAlign::Center, .justify = FlexJustify::Center}, std::move(controls)));
  } else {
    root->addChild(createToolbar());
    root->addChild(createOptions());
  }
  if (m_fullscreen) {
    auto scroll =
        ui::scrollView({.contentScale = contentScale(), .viewportPaddingV = 0, .participatesInLayout = false});
    auto mosaic = std::make_unique<WallpaperMosaic>(
        *scroll, m_thumbnails, m_visibleEntries, contentScale(),
        [this] {
          updateCaption();
          PanelManager::instance().refresh();
        },
        [this](std::size_t index) { onActivate(index); }
    );
    m_mosaic = mosaic.get();
    scroll->content()->addChild(std::move(mosaic));
    root->addChild(ui::column({.out = &m_stage, .flexGrow = 1.0F}, std::move(scroll)));
    root->addChild(
        ui::label(
            {.out = &m_status,
             .font = {.size = scaled(Style::fontSizeTitle), .weight = FontWeight::Bold},
             .maxLines = 1,
             .textAlign = TextAlign::Center,
             .ellipsize = TextEllipsize::Middle,
             .baselineMode = LabelBaselineMode::TextFixedHeight}
        )
    );
    return root;
  }
  root->addChild(
      ui::label(
          {.out = &m_status,
           .font = {.size = scaled(Style::fontSizeBody)},
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
           .visible = false}
      )
  );
  root->addChild(
      ui::virtualGridView(
          {.out = &m_grid,
           .contentScale = contentScale(),
           .minCellWidth = scaled(kTileMinWidth),
           .squareCells = false,
           .columnGap = scaled(Style::spaceSm),
           .rowGap = scaled(Style::spaceSm),
           .overscanRows = 1,
           .itemCursorShape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
           .adapter = this,
           .flexGrow = 1.0F,
           .configure = [this](VirtualGridView& grid) {
             grid.setFillWidth(true);
             grid.setCellHeight(scaled(kTileHeight) + (m_showNames ? WallpaperTile::captionHeight(contentScale()) : 0));
           }}
      )
  );
  return root;
}

void WallpaperPicker::updateCaption() {
  const auto index = m_mosaic->index();
  if (index >= itemCount()) {
    return;
  }
  // Reserve the same line for folder names, filenames and empty search results.
  // Resizing the viewport during a hover would cancel an in-flight scroll.
  const auto& entry = m_visibleEntries[index];
  m_status->setText(entry.name);
  m_status->setOpacity(m_showNames || entry.isDir ? 1.0F : 0.0F);
}

void WallpaperPicker::setActive(bool active) {
  if (!active) {
    m_chooser.cancel();
    PanelManager::instance().setExternalDialogActive(false);
    if (m_scanner) {
      m_scanner->setOnComplete(nullptr);
    }
    m_thumbnailPendingSub.disconnect();
    return;
  }
  if (m_scanner) {
    m_scanner->setOnComplete([this] { updateEntries(); });
  }
  if (m_thumbnails) {
    m_thumbnailPendingSub = m_thumbnails->subscribePendingUpload([this] {
      m_pendingUpload = true;
      PanelManager::instance().refresh();
    });
  }
  restoreFolder();
}

void WallpaperPicker::onClose() {
  if (m_grid) {
    m_grid->setAdapter(nullptr);
  }
  m_mosaic = nullptr;
  m_compact = false;
  m_color = nullptr;
  m_stage = nullptr;
  m_grid = nullptr;
  m_status = nullptr;
  m_filter = nullptr;
  m_options = nullptr;
  m_up = m_folder = nullptr;
  m_renderer = nullptr;
  m_root = nullptr;
  m_navStack.clear();
  m_visibleEntries.clear();
  m_pendingUpload = false;
}

void WallpaperPicker::doLayout(Renderer& renderer, float width, float height) {
  m_renderer = &renderer;
  if (m_mosaic) {
    const float inset = std::min(scaled(Style::spaceLg * 2), height * 0.045F);
    m_root->setPadding(inset * 0.75F, inset, inset, inset);
    const bool compact = width < scaled(Style::fontSizeBody * 70);
    if (compact != m_compact) {
      m_compact = compact;
      const auto color = i18n::tr("wallpaper.panel.choose-color");
      m_color->setText(compact ? "" : color);
      m_color->setTooltip(compact ? color : "");
    }
    m_folder->setMaxWidth(std::min(width * (compact ? 0.14F : 0.20F), scaled(Style::fontSizeBody * 13)));
    const float searchWidth = std::min(scaled(Style::fontSizeBody * 19), width * 0.25F);
    m_filter->setSize(searchWidth, scaled(Style::controlHeight));
  }
  m_root->setSize(width, height);
  m_root->layout(renderer);
  if (m_mosaic) {
    m_mosaic->resize(renderer, m_stage->width(), m_stage->height());
  }
}

void WallpaperPicker::doUpdate(Renderer& renderer) {
  m_renderer = &renderer;
  const auto current = FileUtils::normalizeWallpaperPath(currentWallpaperPathForSelection());
  if (m_pendingUpload || current != m_current) {
    if (m_pendingUpload && m_thumbnails) {
      (void)m_thumbnails->uploadPending(renderer.textureManager());
    }
    m_pendingUpload = false;
    m_current = current;
    if (m_mosaic) {
      m_mosaic->refreshTextures(m_current);
    } else {
      m_grid->notifyDataChanged();
    }
  }
}

std::unique_ptr<Node> WallpaperPicker::createTile() {
  auto tile = std::make_unique<WallpaperTile>(0, 0, contentScale());
  tile->setThumbnailService(m_thumbnails);
  tile->setShowName(m_showNames);
  return tile;
}

void WallpaperPicker::bindTile(Node& node, std::size_t index, ItemState state) {
  auto& tile = static_cast<WallpaperTile&>(node);
  const auto& entry = m_visibleEntries[index];
  tile.setCellSize(tile.width(), tile.height());
  tile.setEntry(entry, *m_renderer);
  state.chosen = !entry.isDir && FileUtils::normalizeWallpaperPath(entry.absPath.string()) == m_current;
  tile.setItemState(state);
}

void WallpaperPicker::onActivate(std::size_t index) {
  if (index >= itemCount()) {
    return;
  }
  const auto& entry = m_visibleEntries[index];
  if (entry.isDir) {
    m_navStack.push_back(entry.absPath);
    m_filter->setValue({});
    scan();
  } else {
    applyWallpaperPath(entry.absPath.string());
  }
}

InputArea* WallpaperPicker::initialFocusArea() const { return m_filter ? m_filter->inputArea() : nullptr; }

bool WallpaperPicker::handleKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit) {
  if (!pressed || preedit || !itemCount()) {
    return false;
  }
  auto& dispatcher = PanelManager::instance().inputDispatcher();
  const auto* focus = dispatcher.focusedArea();
  const auto matches = [&](KeybindAction action) { return KeybindMatcher::matches(action, sym, modifiers); };
  if (m_mosaic) {
    if (focus && focus != initialFocusArea()) {
      return false;
    }
    if (matches(KeybindAction::Validate)) {
      onActivate(m_mosaic->index());
      return true;
    }
    if (matches(KeybindAction::Up)) {
      return m_mosaic->move(0, -1);
    }
    if (matches(KeybindAction::Down)) {
      return m_mosaic->move(0, 1);
    }
    const bool left = matches(KeybindAction::Left);
    if (!left && !matches(KeybindAction::Right)) {
      return false;
    }
    // At the end of a search, navigate the matching pictures. A selection
    // or a caret inside the query still belongs to the text field.
    if (focus && !m_filter->value().empty()) {
      const auto text = m_filter->textInputState();
      if (text.cursor != text.anchor || !std::cmp_equal(text.cursor, text.surroundingText.size())) {
        return false;
      }
    }
    return m_mosaic->move(left ? -1 : 1, 0);
  }
  if (focus && focus != m_grid->focusArea()) {
    if (focus != initialFocusArea() || !matches(KeybindAction::Down)) {
      return false;
    }
    dispatcher.setFocus(m_grid->focusArea());
    m_grid->setSelectedIndex(0);
    return true;
  }
  const auto selected = m_grid->selectedIndex();
  auto index = selected.value_or(0);
  if (matches(KeybindAction::Validate)) {
    onActivate(index);
    return true;
  }
  if (matches(KeybindAction::Left)) {
    index = index > 0 ? index - 1 : 0;
  } else if (matches(KeybindAction::Right)) {
    index = std::min(index + 1, itemCount() - 1);
  } else if (matches(KeybindAction::Up)) {
    index = m_grid->verticalIndex(index, -1);
  } else if (matches(KeybindAction::Down)) {
    index = m_grid->verticalIndex(index, 1);
  } else {
    return false;
  }
  dispatcher.setFocus(m_grid->focusArea());
  m_grid->setSelectedIndex(selected ? index : 0);
  return true;
}

void WallpaperPicker::openFolder() {
  PanelManager::instance().setExternalDialogActive(true);
  m_chooser.open(
      {.title = i18n::tr("wallpaper.panel.choose-folder"),
       .startDirectory = activeDirectoryForSelection(),
       .directory = true},
      [this](FileChooser::Result result) {
        PanelManager::instance().setExternalDialogActive(false);
        if (result.status == FileChooser::Status::Selected) {
          if (m_config
              && !m_config->setStateStringArray(
                  "wallpaper_panel", "folder", {rootDirectoryForSelection().string(), result.path.string()}
              )) {
            kLog.warn("could not save the selected wallpaper folder");
          }
          m_navStack = {std::move(result.path)};
          scan();
        } else if (result.status == FileChooser::Status::Failed) {
          m_status->setText(i18n::tr("wallpaper.panel.folder-error"));
          m_status->setOpacity(1.0F);
          m_status->setVisible(true);
          PanelManager::instance().refresh();
        }
      }
  );
}

void WallpaperPicker::restoreFolder() {
  m_navStack = {rootDirectoryForSelection()};
  // A different configured folder (for example on a second monitor) takes precedence.
  if (m_config) {
    const auto saved = m_config->stateStringArray("wallpaper_panel", "folder");
    std::error_code ec;
    if (saved
        && saved->size() == 2
        && saved->front() == m_navStack.front()
        && std::filesystem::path(saved->back()).is_absolute()
        && std::filesystem::is_directory(saved->back(), ec)) {
      m_navStack.front() = saved->back();
    }
  }
  scan();
}

void WallpaperPicker::scan() {
  const auto dir = activeDirectoryForSelection();
  const auto name = dir.filename().string();
  m_folder->setText(name.empty() ? i18n::tr("wallpaper.panel.choose-folder") : name);
  m_up->setVisible(m_navStack.size() > 1);
  if (m_scanner && !dir.empty()) {
    m_scanner->requestScan(dir, m_flatten);
  }
  updateEntries();
}

void WallpaperPicker::updateEntries(bool filtering) {
  const auto dir = activeDirectoryForSelection();
  const auto* result = m_scanner ? m_scanner->cached(dir, m_flatten) : nullptr;
  const auto query = StringUtils::toLower(m_filter->value());
  std::vector<WallpaperEntry> previous;
  if (filtering && m_mosaic) {
    previous.swap(m_visibleEntries);
  }
  m_visibleEntries.clear();
  if (result) {
    for (const auto& entry : result->entries) {
      if (query.empty() || StringUtils::toLower(entry.name).contains(query)) {
        m_visibleEntries.push_back(entry);
      }
    }
  }
  // The scanner already returns folders first, then pictures in natural name order.
  auto files = std::ranges::find(m_visibleEntries, false, &WallpaperEntry::isDir);
  const auto sort = kSorts[m_sort].key;
  if (sort == "name_desc") {
    std::reverse(files, m_visibleEntries.end());
  } else if (sort == "random") {
    std::shuffle(files, m_visibleEntries.end(), Random::rng());
  } else if (sort == "date_asc" || sort == "date_desc") {
    std::stable_sort(files, m_visibleEntries.end(), [sort](const WallpaperEntry& a, const WallpaperEntry& b) {
      if (a.hasMtime != b.hasMtime) {
        return a.hasMtime;
      }
      return sort == "date_asc" ? a.mtime < b.mtime : a.mtime > b.mtime;
    });
  }
  if (filtering
      && m_mosaic
      && !previous.empty()
      && std::ranges::equal(previous, m_visibleEntries, {}, &WallpaperEntry::absPath, &WallpaperEntry::absPath)) {
    return;
  }
  if (!itemCount()) {
    m_status->setOpacity(1.0F);
    const bool loading = m_scanner && m_scanner->scanning(dir, m_flatten);
    m_status->setText(
        i18n::tr(
            loading             ? "wallpaper.panel.loading"
                : query.empty() ? "wallpaper.panel.empty"
                                : "wallpaper.panel.no-results"
        )
    );
  }
  if (m_mosaic) {
    m_current = FileUtils::normalizeWallpaperPath(currentWallpaperPathForSelection());
    m_mosaic->reset(m_current, filtering);
    return;
  }
  m_status->setVisible(!itemCount());
  m_grid->setSelectedIndex(std::nullopt);
  m_grid->scrollView().setScrollOffset(0);
  m_grid->notifyDataChanged();
  PanelManager::instance().refresh();
}

std::filesystem::path WallpaperPicker::rootDirectoryForSelection() const {
  if (m_config == nullptr) {
    return {};
  }
  const auto& wp = m_config->config().wallpaper;
  const ThemeMode configured = shellThemeMode(m_config->config().theme);
  const bool isLight = m_themeService != nullptr ? m_themeService->isLightMode() : configured == ThemeMode::Light;
  const ThemeMode mode = wallpaper::effectiveThemeMode(configured, isLight);

  if (m_connector.empty() || !wp.perMonitorDirectories) {
    return std::filesystem::path(wallpaper::resolveGlobalWallpaperDirectory(wp, mode));
  }

  if (m_wayland != nullptr) {
    for (const auto& out : m_wayland->outputs()) {
      if (out.connectorName == m_connector) {
        return std::filesystem::path(wallpaper::resolveWallpaperDirectory(wp, out, mode));
      }
    }
  }
  return std::filesystem::path(wallpaper::resolveGlobalWallpaperDirectory(wp, mode));
}

std::filesystem::path WallpaperPicker::activeDirectoryForSelection() const {
  if (!m_navStack.empty()) {
    return m_navStack.back();
  }
  return rootDirectoryForSelection();
}

std::string WallpaperPicker::currentWallpaperPathForSelection() const {
  if (m_config == nullptr) {
    return {};
  }

  return m_connector.empty() ? m_config->wallpaper().defaultPath() : m_config->wallpaper().pathFor(m_connector);
}

std::optional<Color> WallpaperPicker::selectedFillColor() const {
  if (m_config == nullptr) {
    return std::nullopt;
  }

  const auto& wp = m_config->config().wallpaper;
  Color sourceColor;
  const auto path = currentWallpaperPathForSelection();
  if (path.starts_with("color:") && tryParseHexColor(path.substr(6), sourceColor)) {
    return sourceColor;
  }

  if (!m_connector.empty()) {
    for (const auto& ovr : wp.monitorOverrides) {
      if (ovr.match == m_connector && ovr.fillColor.has_value()) {
        return resolveColorSpec(*ovr.fillColor);
      }
    }
  }

  if (wp.fillColor.has_value()) {
    return resolveColorSpec(*wp.fillColor);
  }
  return std::nullopt;
}

std::vector<std::string> WallpaperPicker::allMonitorConnectors() const {
  std::vector<std::string> connectors;
  if (m_wayland == nullptr) {
    return connectors;
  }
  for (const auto& out : m_wayland->outputs()) {
    if (!out.connectorName.empty()) {
      connectors.push_back(out.connectorName);
    }
  }
  return connectors;
}

void WallpaperPicker::applyWallpaperPath(const std::string& path) {
  if (!m_config) {
    return;
  }
  const std::optional<std::string> target = m_connector.empty() ? std::nullopt : std::optional{m_connector};
  m_config->setWallpaperPath(target, path, allMonitorConnectors());
  if (m_mosaic) {
    PanelManager::instance().closePanel();
  } else {
    PanelManager::instance().refresh();
  }
}

void WallpaperPicker::applyColorWallpaper() {
  ColorPickerDialogOptions options;
  options.title = i18n::tr("wallpaper.panel.color-title");
  if (auto color = selectedFillColor()) {
    options.initialColor = *color;
  } else if (auto last = ColorPickerDialog::lastResult()) {
    options.initialColor = *last;
  }
  (void)ColorPickerDialog::open(std::move(options), [this](std::optional<Color> color) {
    if (m_root && color) {
      applyWallpaperPath("color:" + formatRgbHex(*color));
    }
  });
}

PanelPlacement WallpaperPanel::panelPlacement() const noexcept {
  return m_config ? m_config->config().shell.panel.wallpaperPlacement : PanelPlacement::Fullscreen;
}

void WallpaperPanel::create() {
  m_picker.setContentScale(contentScale());
  m_picker.setPanelCardOpacity(panelCardOpacity());
  m_picker.setFullscreen(!hasDecoration());
  if (!hasDecoration()) {
    setRoot(m_picker.create());
    return;
  }
  auto header = ui::row(
      {.align = FlexAlign::Center, .gap = scaled(Style::spaceSm)},
      ui::label(
          {.text = i18n::tr("wallpaper.panel.title"),
           .font = {.size = scaled(Style::fontSizeHeader), .weight = FontWeight::Bold},
           .flexGrow = 1.0F}
      ),
      m_picker.createHeaderActions()
  );
  auto host = ui::column({.out = &m_host, .flexGrow = 1.0F});
  auto body = m_picker.create();
  body->setParticipatesInLayout(false);
  host->addChild(std::move(body));
  setRoot(ui::column({.align = FlexAlign::Stretch, .gap = scaled(Style::spaceMd)}, std::move(header), std::move(host)));
}

void WallpaperPanel::doLayout(Renderer& renderer, float width, float height) {
  if (!m_host) {
    m_picker.layout(renderer, width, height);
    return;
  }
  root()->setSize(width, height);
  root()->layout(renderer);
  m_picker.layout(renderer, m_host->width(), m_host->height());
}

float WallpaperPanel::measureContentHeight(Renderer&, float) {
  const float fixed = root()->height() - m_picker.sizingScroll()->contentViewportHeight();
  return std::max(
      scaled(control_center::kMinPanelHeight - 2 * Style::panelPadding), fixed + m_picker.scrollContentHeight()
  );
}

void WallpaperPanel::onClose() {
  m_picker.setActive(false);
  m_picker.onClose();
  m_host = nullptr;
  clearReleasedRoot();
}
