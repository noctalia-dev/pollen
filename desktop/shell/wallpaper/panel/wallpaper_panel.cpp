#include "shell/wallpaper/panel/wallpaper_panel.h"

#include "config/config_service.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/random.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "shell/dialogs/color_picker_dialog.h"
#include "shell/panel/panel_manager.h"
#include "shell/wallpaper/panel/wallpaper_tile.h"
#include "shell/wallpaper/wallpaper_paths.h"
#include "theme/custom_palettes.h"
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

namespace {
  constexpr float kTileMinWidth = Style::controlHeightLg * 4;
  constexpr float kTileHeight = kTileMinWidth * 2 / 3;
  constexpr float kPaletteMinWidth = Style::controlHeightLg * 5.5F;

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
    : m_wayland(wayland), m_config(config), m_thumbnails(thumbnails), m_scanner(scanner), m_themeService(themeService),
      m_palettes(*config, *themeService) {}

std::unique_ptr<Flex> WallpaperPicker::createHeaderActions() {
  auto actions = ui::row(
      {.align = FlexAlign::Center, .gap = scaled(Style::spaceSm), .flexGrow = 1.0F},
      ui::input(
          {.out = &m_filter,
           .placeholder = i18n::tr("wallpaper.panel.filter-placeholder"),
           .font = TextFont{.size = scaled(Style::fontSizeBody)},
           .controlHeight = scaled(Style::controlHeightSm),
           .clearButtonEnabled = true,
           .minLayoutWidth = scaled(2 * Style::controlHeightSm),
           .surfaceOpacity = panelCardOpacity(),
           .flexGrow = 1.0F,
           .onChange = [this](const std::string&) { updateEntries(); }}
      )
  );
  actions->setPadding(0.0F, 0.0F, 0.0F, scaled(Style::spaceSm));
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
               openRoot();
             }}
        )
    );
  }
  actions->addChild(
      ui::button(
          {.out = &m_optionsButton,
           .glyph = "adjustments-horizontal",
           .glyphSize = scaled(control_center::kActionGlyphSize),
           .controlHeight = scaled(Style::controlHeightSm),
           .variant = ButtonVariant::Ghost,
           .tooltip = i18n::tr("wallpaper.panel.options"),
           .onClick = [this] { toggleOptions(); }}
      )
  );
  return actions;
}

void WallpaperPicker::toggleOptions() {
  const bool open = !m_optionsButton->selected();
  m_optionsButton->setSelected(open);
  if (!open) {
    showPalettes(false);
  }
  m_options->setHitTestVisible(open);
  m_options->setExcludeSubtreeFromTabOrder(!open);
  PanelManager::instance().animateLayout(
      *m_options, optionsHeight(), open ? scaled(kOptionsHeight) : 0.0F,
      [root = m_root, options = m_options](float height) {
        options->setVisible(height > 0);
        root->setPadding(height, 0, 0, 0);
      }
  );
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
  const auto& theme = m_config->config().theme;
  std::vector<ui::SegmentedOption> sources;
  for (const auto& option : kPaletteSources) {
    if (option.value != PaletteSource::Custom
        || theme.source == option.value
        || !pollen::desktop::theme::availableCustomPalettes().empty()) {
      sources.push_back({.label = i18n::tr(option.labelKey)});
    }
  }
  std::vector<ui::SegmentedOption> modes;
  for (const auto& option : kThemeModes) {
    modes.push_back({.label = i18n::tr(option.labelKey)});
  }
  const float height = scaled(Style::controlHeightSm);
  auto colors = ui::row(
      {.align = FlexAlign::Center, .gap = scaled(Style::spaceMd)},
      ui::segmented(
          {.out = &m_paletteSource,
           .options = std::move(sources),
           .selectedIndex = static_cast<std::size_t>(theme.source),
           .scale = contentScale(),
           .compact = true,
           .surfaceOpacity = panelCardOpacity(),
           .onChange = [this](std::size_t index) { applyPaletteSource(kPaletteSources[index].value); }}
      ),
      ui::button(
          {.out = &m_paletteButton,
           .text = m_palettes.currentLabel(),
           .glyph = "palette",
           .font = TextFont{.size = scaled(Style::fontSizeBody)},
           .glyphSize = scaled(Style::baseGlyphSize),
           .controlHeight = height,
           .contentAlign = ButtonContentAlign::Start,
           .variant = ButtonVariant::Outline,
           .tooltip = i18n::tr("wallpaper.panel.choose-palette"),
           .flexGrow = 1.0F,
           .onClick = [this] { showPalettes(!palettesShown()); }}
      ),
      ui::segmented(
          {.out = &m_themeMode,
           .options = std::move(modes),
           .selectedIndex = static_cast<std::size_t>(theme.mode),
           .scale = contentScale(),
           .compact = true,
           .surfaceOpacity = panelCardOpacity(),
           .onChange = [this](std::size_t index) { m_config->setThemeMode(kThemeModes[index].value); }}
      )
  );
  auto choices = ui::row(
      {.align = FlexAlign::Center, .gap = scaled(Style::spaceMd)},
      ui::select(
          {.options = std::move(sorts),
           .selectedIndex = m_sort,
           .fontSize = scaled(Style::fontSizeBody),
           .controlHeight = height,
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
           .controlHeight = height,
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
      ui::toggle(
          {.checked = m_flatten,
           .onChange =
               [this](bool checked) {
                 m_flatten = checked;
                 if (m_config) {
                   m_config->setStateBool("wallpaper_panel", "flatten", checked);
                 }
                 scan();
               }}
      ),
      ui::button(
          {.glyph = "refresh",
           .glyphSize = scaled(Style::baseGlyphSize),
           .controlHeight = height,
           .variant = ButtonVariant::Ghost,
           .tooltip = i18n::tr("wallpaper.panel.refresh"),
           .onClick =
               [this] {
                 if (m_scanner) {
                   m_scanner->invalidate();
                 }
                 scan();
               }}
      ),
      ui::button(
          {.glyph = "color-picker",
           .glyphSize = scaled(Style::baseGlyphSize),
           .controlHeight = height,
           .variant = ButtonVariant::Ghost,
           .tooltip = i18n::tr("wallpaper.panel.choose-color"),
           .onClick = [this] { applyColorWallpaper(); }}
      )
  );
  return ui::column(
      {.out = &m_options,
       .align = FlexAlign::Stretch,
       .gap = scaled(Style::spaceSm),
       .visible = false,
       .participatesInLayout = false},
      std::move(colors), std::move(choices)
  );
}

std::unique_ptr<Flex> WallpaperPicker::create() {
  m_flatten = m_config && m_config->stateBool("wallpaper_panel", "flatten").value_or(false);
  m_palettes.setContentScale(contentScale());
  auto root = ui::column({.out = &m_root, .align = FlexAlign::Stretch, .gap = scaled(Style::spaceMd)});
  root->setClipChildren(true, scaled(Style::panelPadding));
  root->addChild(createOptions());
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
           .columnGap = scaled(Style::spaceXs),
           .rowGap = scaled(Style::spaceXs),
           .overscanRows = 1,
           .itemCursorShape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
           .adapter = this,
           .flexGrow = 1.0F,
           .configure = [this](VirtualGridView& grid) {
             grid.setFillWidth(true);
             grid.setCellHeight(scaled(kTileHeight));
             grid.setRowWheelStep(false);
             grid.scrollView().setWheelAnimationDuration((Style::animFast + Style::animNormal) * 0.5F);
           }}
      )
  );
  return root;
}

void WallpaperPicker::setActive(bool active) {
  if (!active) {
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
  openRoot();
}

void WallpaperPicker::onClose() {
  m_grid->setAdapter(nullptr);
  m_grid = nullptr;
  m_status = nullptr;
  m_filter = nullptr;
  m_options = nullptr;
  m_paletteSource = m_themeMode = nullptr;
  m_optionsButton = m_paletteButton = nullptr;
  m_renderer = nullptr;
  m_root = nullptr;
  m_navStack.clear();
  m_visibleEntries.clear();
  m_pendingUpload = false;
}

void WallpaperPicker::doLayout(Renderer& renderer, float width, float height) {
  m_renderer = &renderer;
  m_root->setSize(width, height);
  m_root->layout(renderer);
  if (m_options->visible()) {
    // Slide the full-size controls under the header, keeping the grid at the same distance below them.
    const float full = scaled(kOptionsHeight);
    m_options->arrange(renderer, {0, optionsHeight() - full, width, full - scaled(Style::spaceMd)});
  }
}

void WallpaperPicker::doUpdate(Renderer& renderer) {
  m_renderer = &renderer;
  const auto& theme = m_config->config().theme;
  m_paletteSource->setSelectedIndexSilently(static_cast<std::size_t>(theme.source));
  m_themeMode->setSelectedIndexSilently(static_cast<std::size_t>(theme.mode));
  m_paletteButton->setText(m_palettes.currentLabel());
  if (palettesShown()) {
    updatePalettes();
  }
  // Light and dark mode can have their own folders.
  if (!m_navStack.empty() && m_navStack.front() != rootDirectoryForSelection()) {
    openRoot();
  }
  const auto current = FileUtils::normalizeWallpaperPath(currentWallpaperPathForSelection());
  if (m_pendingUpload || current != m_current) {
    if (m_pendingUpload && m_thumbnails) {
      (void)m_thumbnails->uploadPending(renderer.textureManager());
    }
    m_pendingUpload = false;
    m_current = current;
    m_grid->notifyDataChanged();
  }
}

std::unique_ptr<Node> WallpaperPicker::createTile() {
  auto tile = std::make_unique<WallpaperTile>(0, 0, contentScale());
  tile->setThumbnailService(m_thumbnails);
  return tile;
}

void WallpaperPicker::bindTile(Node& node, std::size_t index, ItemState state) {
  auto& tile = static_cast<WallpaperTile&>(node);
  const auto& entry = m_visibleEntries[index];
  tile.setCellSize(tile.width(), tile.height());
  tile.setEntry(entry, *m_renderer, isParentTile(index));
  state.chosen = !entry.isDir && FileUtils::normalizeWallpaperPath(entry.absPath.string()) == m_current;
  tile.setItemState(state);
}

std::string WallpaperPicker::itemTooltip(std::size_t index) const {
  return isParentTile(index) ? i18n::tr("wallpaper.panel.navigate-up") : std::string{};
}

void WallpaperPicker::onActivate(std::size_t index) {
  if (index >= itemCount()) {
    return;
  }
  const auto& entry = m_visibleEntries[index];
  if (entry.isDir) {
    if (isParentTile(index)) {
      m_navStack.pop_back();
    } else {
      m_navStack.push_back(entry.absPath);
    }
    scan();
  } else {
    applyWallpaperPath(entry.absPath.string());
  }
}

InputArea* WallpaperPicker::initialFocusArea() const { return m_filter ? m_filter->inputArea() : nullptr; }

bool WallpaperPicker::handleKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit) {
  VirtualGridAdapter& items = palettesShown() ? static_cast<VirtualGridAdapter&>(m_palettes) : *this;
  if (!pressed || preedit || !items.itemCount()) {
    return false;
  }
  auto& dispatcher = PanelManager::instance().inputDispatcher();
  const auto* focus = dispatcher.focusedArea();
  const auto matches = [&](KeybindAction action) { return KeybindMatcher::matches(action, sym, modifiers); };
  const bool backspace = KeySymbol::isBackspace(sym) && modifiers == 0;
  if ((palettesShown() ? m_palettes.isParentTile(0) : isParentTile(0))
      && (backspace ? focus != initialFocusArea() : matches(KeybindAction::ParentFolder))) {
    items.onActivate(0);
    return true;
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
    items.onActivate(index);
    return true;
  }
  if (matches(KeybindAction::Left)) {
    index = index > 0 ? index - 1 : 0;
  } else if (matches(KeybindAction::Right)) {
    index = std::min(index + 1, items.itemCount() - 1);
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

void WallpaperPicker::openRoot() {
  m_navStack = {rootDirectoryForSelection()};
  scan();
}

void WallpaperPicker::scan() {
  const auto dir = activeDirectoryForSelection();
  if (m_scanner && !dir.empty()) {
    m_scanner->requestScan(dir, m_flatten);
  }
  updateEntries();
}

bool WallpaperPicker::palettesShown() const { return m_paletteButton && m_paletteButton->selected(); }

void WallpaperPicker::showPalettes(bool show) {
  if (show == palettesShown()) {
    return;
  }
  m_paletteButton->setSelected(show);
  m_filter->setPlaceholder(
      i18n::tr(show ? "wallpaper.panel.palette-filter-placeholder" : "wallpaper.panel.filter-placeholder")
  );
  m_grid->setAdapter(show ? static_cast<VirtualGridAdapter*>(&m_palettes) : this);
  m_grid->setMinCellWidth(scaled(show ? kPaletteMinWidth : kTileMinWidth));
  m_grid->setCellHeight(scaled(show ? Style::controlHeightLg : kTileHeight));
  m_palettes.reset();
  m_filter->setValue({});
  updateEntries();
}

void WallpaperPicker::updatePalettes() {
  const auto previousCount = m_palettes.itemCount();
  if (!m_palettes.sync(m_filter->value())) {
    return;
  }
  // Picking a palette keeps the list, and with it the keyboard and scroll positions.
  if (m_palettes.itemCount() != previousCount) {
    m_grid->setSelectedIndex(std::nullopt);
    m_grid->scrollView().setScrollOffset(0);
  }
  const bool empty = m_palettes.itemCount() == 0;
  if (empty) {
    m_status->setText(i18n::tr(m_palettes.statusKey()));
  }
  m_status->setVisible(empty);
  m_grid->notifyDataChanged();
  if (m_filter->value().empty()) {
    m_grid->scrollToIndex(m_palettes.anchorIndex());
  }
  PanelManager::instance().refresh();
}

void WallpaperPicker::applyPaletteSource(PaletteSource source) {
  if (palettesShown()) {
    m_filter->setValue({});
  }
  if (source == PaletteSource::Custom) {
    const auto palettes = pollen::desktop::theme::availableCustomPalettes();
    const auto& current = m_config->config().theme.customPalette;
    if (!palettes.empty()) {
      const bool found = std::ranges::contains(palettes, current, &pollen::desktop::ipc::community::Palette::name);
      (void)m_config->setThemeColorScheme(source, std::string(found ? current : palettes.front().name));
    }
    return;
  }
  (void)m_config->setOverride({"theme", "source"}, std::string{enumToKey(kPaletteSources, source)});
}

void WallpaperPicker::updateEntries() {
  if (palettesShown()) {
    updatePalettes();
    return;
  }
  const auto dir = activeDirectoryForSelection();
  const auto* result = m_scanner ? m_scanner->cached(dir, m_flatten) : nullptr;
  const auto query = StringUtils::toLower(m_filter->value());
  m_visibleEntries.clear();
  if (m_navStack.size() > 1) {
    const auto& parent = m_navStack[m_navStack.size() - 2];
    const auto name = parent.filename().string();
    m_visibleEntries.push_back(
        {.name = name.empty() ? parent.string() : name, .absPath = parent, .isDir = true, .mtime = {}}
    );
  }
  const auto navigationCount = m_visibleEntries.size();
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
  const bool empty = itemCount() == navigationCount;
  if (empty) {
    const bool loading = m_scanner && m_scanner->scanning(dir, m_flatten);
    m_status->setText(
        i18n::tr(
            loading             ? "wallpaper.panel.loading"
                : query.empty() ? "wallpaper.panel.empty"
                                : "wallpaper.panel.no-results"
        )
    );
  }
  m_status->setVisible(empty);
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
  PanelManager::instance().refresh();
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
  return m_config ? m_config->config().shell.panel.wallpaperPlacement : PanelPlacement::Attached;
}

void WallpaperPanel::create() {
  m_picker.setContentScale(contentScale());
  m_picker.setPanelCardOpacity(panelCardOpacity());
  auto header = ui::row(
      {.align = FlexAlign::Center, .gap = scaled(Style::spaceSm)},
      ui::label(
          {.text = i18n::tr("wallpaper.panel.title"),
           .font = {.size = scaled(Style::fontSizeHeader), .weight = FontWeight::Bold},
           .maxWidth = scaled(Style::fontSizeHeader * 8),
           .maxLines = 1}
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
  root()->setSize(width, height);
  root()->layout(renderer);
  m_picker.layout(renderer, m_host->width(), m_host->height());
}

float WallpaperPanel::measureContentHeight(Renderer&, float) {
  const float fixed = root()->height() - m_picker.sizingScroll()->contentViewportHeight();
  return std::max(
      scaled(control_center::kMinPanelHeight - 2 * Style::panelPadding) + m_picker.optionsHeight(),
      fixed + m_picker.scrollContentHeight()
  );
}

void WallpaperPanel::onClose() {
  m_picker.setActive(false);
  m_picker.onClose();
  m_host = nullptr;
  clearReleasedRoot();
}
