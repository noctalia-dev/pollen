#include "shell/desktop/icons/desktop_icons.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "core/deferred_call.h"
#include "core/input/key_modifiers.h"
#include "core/log.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "icons/icon_resolver.h"
#include "net/url_open.h"
#include "notification/notifications.h"
#include "render/core/renderer.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "shell/bar/bar.h"
#include "shell/desktop/desktop_output.h"
#include "shell/desktop/icons/desktop_icon_layout.h"
#include "shell/panel/panel_placement.h"
#include "shell/wayland/layer_surface.h"
#include "system/desktop_entry_launch.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/item_state.h"
#include "ui/style.h"
#include "util/file_utils.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <linux/input-event-codes.h>
#include <utility>
#include <wayland-client-protocol.h>

namespace {
  constexpr Logger kLog("desktop-icons");

  void openFailed(const std::string& name) {
    notify::error("Pollen Desktop", i18n::tr("desktop-menu.open-failed"), name);
  }

  bool openFile(const DesktopFile& file, const ConfigService& config, std::string token) {
    if (file.directory) {
      return net::fileManager(net::FileManagerAction::OpenFolders, {&file.path, 1}, token, [name = file.name] {
        openFailed(name);
      });
    }
    if (!file.isLauncher()) {
      return net::openFile(file.path, token, [name = file.name] { openFailed(name); });
    }
    const auto entry = file.application();
    if (!entry) {
      return net::revealFile(file.path, token);
    }
    const auto& shell = config.config().shell;
    return desktop_entry_launch::launchEntry(
        *entry,
        {
            .activationToken = std::move(token),
            .runAsSystemdService = shell.launchAppsAsSystemdServices,
            .customCommand = shell.launchAppsCustomCommand,
        }
    );
  }

  std::filesystem::path positionFile() {
    const auto dir = FileUtils::stateDir();
    return dir.empty() ? std::filesystem::path{} : std::filesystem::path(dir) / "desktop-icons.json";
  }

  float iconSize(DesktopIconSize size) {
    switch (size) {
    case DesktopIconSize::Small:
      return 32.0F;
    case DesktopIconSize::Medium:
      return 48.0F;
    case DesktopIconSize::Large:
      return 64.0F;
    }
    std::unreachable();
  }

  std::string resolveIcon(IconResolver& resolver, const DesktopFile& file, int pixels) {
    for (const auto& name : file.icons) {
      const auto& path = resolver.resolve(name, pixels);
      if (!path.empty()) {
        return path;
      }
    }
    return resolver.resolve(file.directory ? "folder" : "text-x-generic", pixels);
  }

  struct Tile {
    DesktopIconCell cell;
    Box* box;
    Box* target;
    Glyph* glyph;
    Label* label;
    Node* artwork;
    Image* preview = nullptr;
    DesktopPreviews::Source source;

    void updatePreview(Renderer& renderer) const {
      if (preview && !source->empty() && preview->sourcePath().empty()) {
        preview->setSourceFile(renderer, *source, {.targetSize = static_cast<int>(preview->width())});
        if (preview->hasImage()) {
          artwork->setVisible(false);
        }
      }
    }

    void paint(ItemState state) const {
      // The wallpaper has no panel surface behind the hover tint.
      const bool active = state.hovered || state.chosen;
      const ItemPart parts[] = {{glyph}, {label}};
      applyItemState(
          *box, state, parts, {.restFill = active ? colorSpecFromRole(ColorRole::SurfaceContainer) : clearColorSpec()}
      );
      if (active) {
        label->clearShadow();
      } else {
        label->setShadow(colorSpecFromRole(ColorRole::Surface, 0.85F), 0.0F, 1.0F);
      }
    }
  };

  Tile fileTile(
      Node& parent, DesktopIconCell cell, const DesktopFile& file, const std::string& icon, float size, float width,
      float height, bool insertHint, Renderer& renderer, DesktopPreviews::Source source
  ) {
    Box* target = nullptr;
    if (insertHint) {
      parent.addChild(
          ui::box({.out = &target, .styleRadius = Style::radiusLg, .width = width, .height = height, .opacity = 0.0F})
      );
      applyItemState(*target, {.dropTarget = true});
    }
    auto tile = ui::box({.styleRadius = Style::radiusLg, .width = width, .height = height});

    auto artwork = ui::node({.width = width, .height = height});
    auto fallback = ui::glyph({.glyph = file.directory ? "folder" : "file", .glyphSize = size});
    fallback->layout(renderer);
    fallback->setPosition((width - fallback->width()) / 2, Style::spaceXs);
    if (!icon.empty()) {
      auto image = ui::image({.width = size, .height = size});
      image->setPosition((width - size) / 2, Style::spaceXs);
      image->setSourceFile(renderer, icon, {.targetSize = static_cast<int>(size)});
      fallback->setVisible(image->loadState() == ImageLoadState::Failed);
      image->setAsyncReadyCallback([source = image.get(), glyph = fallback.get()] {
        glyph->setVisible(source->loadState() == ImageLoadState::Failed);
      });
      artwork->addChild(std::move(image));
    }

    auto label = ui::label({
        .text = file.name,
        .font = TextFont{.size = Style::fontSizeCaption},
        .color = colorSpecFromRole(ColorRole::OnSurface),
        .maxWidth = width - Style::spaceMd,
        .maxLines = file.isLauncher() ? 2 : 1,
        .textAlign = TextAlign::Center,
        .ellipsize = file.isLauncher() ? TextEllipsize::End : TextEllipsize::Middle,
    });
    label->layout(renderer);
    label->setPosition((width - label->width()) / 2, size + Style::spaceSm + Style::spaceXs / 2);
    Tile view{cell, tile.get(), target, fallback.get(), label.get(), artwork.get()};
    artwork->addChild(std::move(fallback));
    tile->addChild(std::move(artwork));
    if (source) {
      auto preview = ui::image({.out = &view.preview, .styleRadius = Style::radiusSm, .width = size, .height = size});
      preview->setPosition((width - size) / 2, Style::spaceXs);
      preview->setAsyncReadyCallback([image = preview.get(), iconGroup = view.artwork] {
        iconGroup->setVisible(!image->hasImage());
      });
      view.source = std::move(source);
      view.updatePreview(renderer);
      tile->addChild(std::move(preview));
    }
    if (file.symlink) {
      const auto diameter = std::clamp(size * 0.4F, 16.0F, 24.0F);
      auto badge = ui::column(
          {.align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .fill = colorSpecFromRole(ColorRole::Primary),
           .radius = diameter / 2,
           .border = colorSpecFromRole(ColorRole::Surface),
           .width = diameter,
           .height = diameter},
          ui::glyph(
              {.glyph = "arrow-up-right",
               .glyphSize = diameter * 0.78F,
               .color = colorSpecFromRole(ColorRole::OnPrimary)}
          )
      );
      badge->layout(renderer);
      badge->setPosition((width - size) / 2 - Style::spaceXs / 2, Style::spaceXs + size - diameter);
      tile->addChild(std::move(badge));
    }
    tile->addChild(std::move(label));
    parent.addChild(std::move(tile));
    view.paint({});
    return view;
  }
} // namespace

struct DesktopIcons::Grid {
  using Cell = DesktopIconCell;
  enum class Source { Icon, Background };
  enum class Click { Activate, KeepSelected, Deselect };

  struct Press {
    float x;
    float y;
    std::optional<Cell> source;
    std::uint32_t serial;
    Click click = Click::Activate;
    bool dragging = false;
    bool systemDrag = false;
    Grid* destination = nullptr;
    std::optional<Cell> offset;
  };

  DesktopIcons& owner;
  wl_output* output;
  LayoutRect bounds;
  int originX = 0;
  int originY = 0;
  IconResolver icons;
  DesktopIconLayout::Grid positions;
  LayerSurface surface;
  std::unique_ptr<Node> root;
  std::vector<Tile> tiles;
  std::unique_ptr<Node> preview;
  std::vector<Tile> previewTiles;
  Box* lasso = nullptr;
  DesktopIconLayout::Selection selected;
  std::optional<Cell> hovered;
  std::optional<Press> press;
  std::shared_ptr<int> lifetime = std::make_shared<int>(0);
  std::filesystem::path lastClick;
  std::chrono::steady_clock::time_point lastClickTime;
  int column = 0;
  float scroll = 0;
  float cellWidth = 0;
  float cellHeight = 0;

  Grid(DesktopIcons& desktop, const WaylandOutput& target)
      : owner(desktop), output(target.output), positions(target.connectorName),
        surface(
            owner.m_wayland,
            {
                .nameSpace = "pollen-desktop-icons",
                .layer = LayerShellLayer::Bottom,
                .anchor =
                    LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
                .exclusiveZone = 0,
                .keyboard = LayerShellKeyboard::OnDemand,
            }
        ) {}

  void activate(const DesktopFile& file) {
    const auto now = std::chrono::steady_clock::now();
    if (lastClick != file.path || now - lastClickTime > std::chrono::milliseconds(400)) {
      lastClick = file.path;
      lastClickTime = now;
      return;
    }
    lastClick.clear();
    owner.open(output, {file});
  }

  LayoutRect frame(Cell cell) const {
    const float start = static_cast<float>(cell.column - column) * cellWidth;
    const float left = bounds.x + (Style::rtl() ? bounds.width - start - cellWidth : start);
    return {
        .x = left + Style::spaceMd / 2,
        .y = bounds.y + static_cast<float>(cell.row) * cellHeight,
        .width = cellWidth - Style::spaceMd,
        .height = cellHeight - Style::spaceMd,
    };
  }

  void placeTiles() {
    std::vector<InputRect> regions;
    for (const auto& tile : tiles) {
      const auto rect = frame(tile.cell);
      tile.box->setPosition(rect.x, rect.y);
      regions.push_back(InputRect::fromLayout(rect));
    }
    surface.setInputRegion(regions);
  }

  Tile createTile(Node& scene, Cell cell, std::size_t index) {
    const auto& file = owner.m_folder.files()[index];
    const auto& config = owner.m_config.config().desktopIcons;
    const auto extent = iconSize(config.size);
    const int pixels = static_cast<int>(std::ceil(extent * surface.effectiveBufferScale()));
    const auto rect = frame(cell);
    return fileTile(
        scene, cell, file, resolveIcon(icons, file, pixels), extent, rect.width, rect.height, config.insertHint,
        surface.renderTarget().renderer(), owner.m_previews.acquire(file)
    );
  }

  void clearPreview() {
    if (preview) {
      surface.setOverlayNode(nullptr);
      previewTiles.clear();
      preview.reset();
    }
  }

  void endPress() {
    if (press && press->destination && press->destination != this) {
      press->destination->clearPreview();
    }
    press.reset();
  }

  void invalidate() {
    endPress();
    selected.clear();
    hovered.reset();
    lastClick.clear();
    tiles.clear();
    cellWidth = 0;
    surface.requestLayout();
  }

  void layout() {
    const auto* info = owner.m_wayland.outputs().find(output);
    if (!info) {
      return;
    }
    auto& context = owner.m_renderer;
    const auto& files = owner.m_folder.files();
    context.makeCurrent(surface.renderTarget());
    Renderer& renderer = surface.renderTarget().renderer();
    const auto width = static_cast<float>(surface.width());
    const auto height = static_cast<float>(surface.height());
    // The background spans the output. The icon surface starts inside the bars' exclusive zones.
    // Full-size panel margins account for only the part of the frame extending past those bars.
    const auto placement = panel_placement::resolve(
        {
            .position = "center",
            .fillWidth = true,
            .fillHeight = true,
            .outputWidth = info->effectiveLogicalWidth(),
            .outputHeight = info->effectiveLogicalHeight(),
            .frame =
                pollen::desktop::config::resolveScreenFrameThickness(owner.m_config.config().shell.screenFrame, *info),
        },
        owner.m_bar.panelBarSlots(output)
    );
    originX = placement.rect.x - placement.marginLeft;
    originY = placement.rect.y - placement.marginTop;
    bounds = {
        .x = static_cast<float>(placement.marginLeft),
        .y = static_cast<float>(placement.marginTop),
        .width = width - static_cast<float>(placement.marginLeft + placement.marginRight),
        .height = height - static_cast<float>(placement.marginTop + placement.marginBottom),
    };
    const auto extent = iconSize(owner.m_config.config().desktopIcons.size);
    cellWidth = std::max(extent + 4 * Style::spaceLg, std::ceil(96 * context.textScale()));
    const float lines = std::ranges::any_of(files, &DesktopFile::isLauncher) ? 2.0F : 1.0F;
    cellHeight = extent + 3 * Style::spaceSm + std::ceil(Style::fontSizeCaption * 1.5F * lines * context.textScale());
    const int rows = std::max(1, static_cast<int>(bounds.height / cellHeight));
    const int columns = std::max(1, static_cast<int>(bounds.width / cellWidth));
    owner.m_layout->arrange(
        positions, files, columns, rows,
        {bounds.x + static_cast<float>(originX), bounds.y + static_cast<float>(originY), bounds.width, cellWidth,
         cellHeight, column, Style::rtl()},
        owner.m_config.config().desktopIcons.locked
    );
    column = std::clamp(column, 0, positions.maxScroll());
    auto scene = ui::node({.width = width, .height = height});
    endPress();
    hovered.reset();
    tiles.clear();
    const auto& slots = positions.slots();
    for (auto it = slots.lower_bound({column, 0}); it != slots.end() && it->first.column < column + columns; ++it) {
      tiles.push_back(createTile(*scene, it->first, it->second));
    }
    owner.m_previews.releaseUnusedFrames();
    placeTiles();
    scene->addChild(
        ui::box({
            .out = &lasso,
            .fill = colorSpecFromRole(ColorRole::Primary, 0.12F),
            .border = colorSpecFromRole(ColorRole::Primary),
            .styleRadius = Style::radiusLg,
            .opacity = 0.0F,
        })
    );
    scene->layout(renderer);
    surface.setSceneRoot(scene.get());
    root = std::move(scene);
    if (!selected.empty()) {
      paint();
    }
  }

  std::optional<Cell> hit(float x, float y) const {
    for (const auto& tile : tiles) {
      if (tile.box->containsScenePoint(x, y)) {
        return tile.cell;
      }
    }
    return std::nullopt;
  }

  void paintHint(const Tile& tile, std::optional<Cell> offset) const {
    if (!tile.target) {
      return;
    }
    tile.target->setOpacity(offset ? 1.0F : 0.0F);
    if (offset) {
      const auto rect = frame(tile.cell + *offset);
      tile.target->setPosition(rect.x, rect.y);
    }
  }

  void paint(float dx = 0, float dy = 0) {
    const bool dragging = press && press->dragging;
    lasso->setOpacity(dragging && !press->source ? 1.0F : 0.0F);
    for (const auto& tile : tiles) {
      const bool chosen = selected.contains(tile.cell);
      const bool moving = dragging && press->source && chosen && (!press->systemDrag || press->destination);
      // Selection starts on press. Keep its fill steady through drag, drop and pointer re-entry.
      tile.paint({.chosen = chosen, .hovered = !chosen && !dragging && hovered == tile.cell});
      tile.box->setTranslate(moving ? dx : 0, moving ? dy : 0);
      tile.box->setZIndex(moving ? 2 : 0);
      paintHint(tile, moving && press->destination == this ? press->offset : std::nullopt);
    }
    surface.requestRedraw();
  }

  void showPreview(const Grid& source, float dx, float dy, std::optional<Cell> offset) {
    if (!preview) {
      owner.m_renderer.makeCurrent(surface.renderTarget());
      preview = ui::node({.width = root->width(), .height = root->height()});
      for (const auto cell : source.selected) {
        auto tile = createTile(*preview, cell, source.positions.slots().at(cell));
        tile.paint({.chosen = true});
        tile.box->setZIndex(2);
        previewTiles.push_back(tile);
      }
      preview->layout(surface.renderTarget().renderer());
      // The destination may decode a different icon size after the pointer stops.
      preview->setInvalidationCallback([this](NodeInvalidation) { surface.requestRedraw(); });
      surface.setOverlayNode(preview.get());
    }
    for (const auto& tile : previewTiles) {
      const auto rect = frame(tile.cell);
      tile.box->setPosition(rect.x + dx, rect.y + dy);
      paintHint(tile, offset);
    }
    surface.requestRedraw();
  }

  void drag(float x, float y) {
    // The pointer grab stays on the source surface across output boundaries.
    const auto& outputs = owner.m_wayland.outputs();
    const auto* from = outputs.find(output);
    if (!from) {
      return;
    }
    const double globalX = static_cast<double>(from->logicalX) + originX + x;
    const double globalY = static_cast<double>(from->logicalY) + originY + y;
    const auto* to = desktop_output::outputAtGlobalPoint(outputs, globalX, globalY);
    auto it = to ? owner.m_grids.find(to->output) : owner.m_grids.end();
    Grid* destination = it == owner.m_grids.end() ? nullptr : it->second.get();
    if (press->destination && press->destination != destination && press->destination != this) {
      press->destination->clearPreview();
    }
    press->destination = destination;
    press->offset.reset();
    if (!destination || destination->cellWidth == 0) {
      return;
    }
    const auto start = frame(*press->source);
    const auto end = destination->frame(*press->source);
    const float dx = static_cast<float>(globalX - to->logicalX - destination->originX) - press->x + start.x - end.x;
    const float dy = static_cast<float>(globalY - to->logicalY - destination->originY) - press->y + start.y - end.y;
    press->offset = destination->positions.snap(
        &positions, selected, destination->column, Style::rtl() ? -dx : dx, dy, destination->cellWidth,
        destination->cellHeight
    );
    if (destination != this) {
      destination->showPreview(*this, dx, dy, press->offset);
    }
  }

  void motion(float x, float y) {
    if (!press) {
      const auto cell = hit(x, y);
      if (cell != hovered) {
        hovered = cell;
        paint();
      }
      return;
    }
    const float dx = x - press->x;
    const float dy = y - press->y;
    if (!press->dragging && std::max(std::abs(dx), std::abs(dy)) < Style::dragStartThreshold) {
      return;
    }
    if (!press->dragging && press->source && press->serial) {
      ClipboardFiles files;
      for (const auto cell : selected) {
        files.paths.push_back(owner.m_folder.files()[positions.slots().at(cell)].path);
      }
      const auto& file = owner.m_folder.files()[positions.slots().at(*press->source)];
      press->systemDrag = owner.m_wayland.extension<FileDrag>().start(
          surface.wlSurface(), press->serial, files, resolveIcon(icons, file, 40)
      );
    }
    press->dragging = true;
    lastClick.clear();
    if (press->source) {
      if (owner.m_config.config().desktopIcons.locked) {
        paint();
        return;
      }
      drag(x, y);
    } else {
      const auto [left, right] = std::minmax(press->x, x);
      const auto [top, bottom] = std::minmax(press->y, y);
      lasso->setPosition(left, top);
      lasso->setFrameSize(right - left, bottom - top);
      selected.clear();
      for (const auto& tile : tiles) {
        const auto rect = frame(tile.cell);
        if (rect.x < right && rect.x + rect.width > left && rect.y < bottom && rect.y + rect.height > top) {
          selected.insert(tile.cell);
        }
      }
    }
    paint(dx, dy);
  }

  void clearOtherDisplays() {
    for (auto& [otherOutput, other] : owner.m_grids) {
      if (otherOutput != output && !other->selected.empty()) {
        other->selected.clear();
        other->lastClick.clear();
        if (!other->tiles.empty()) {
          other->paint();
        }
      }
    }
  }

  void select(std::optional<Cell> cell) {
    clearOtherDisplays();
    if (!cell) {
      selected.clear();
      lastClick.clear();
    } else if (!selected.contains(*cell)) {
      selected = {*cell};
    }
  }

  DesktopIconSelection selection(Cell anchor, PopupAnchorRect menuAnchor) const {
    menuAnchor.x += originX;
    menuAnchor.y += originY;
    DesktopIconSelection result{.output = output, .menuAnchor = menuAnchor, .anchor = anchor};
    result.files.reserve(selected.size());
    for (const auto cell : selected) {
      result.files.push_back(owner.m_folder.files()[positions.slots().at(cell)]);
    }
    return result;
  }

  void button(bool down, float x, float y, std::optional<Cell> cell, std::uint32_t serial) {
    if (down) {
      press = Press{.x = x, .y = y, .source = cell, .serial = serial};
      if (cell && owner.m_wayland.keyboardModifiers() == KeyMod::Ctrl) {
        clearOtherDisplays();
        lastClick.clear();
        // Defer deselection until release so dragging a selected icon keeps the group intact.
        press->click = selected.insert(*cell).second ? Click::KeepSelected : Click::Deselect;
      } else {
        select(cell);
      }
    } else if (press) {
      const auto released = *press;
      endPress();
      auto* target = released.destination;
      if (target
          && released.offset
          && owner.m_layout->move(owner.m_folder.files(), positions, target->positions, selected, *released.offset)) {
        DesktopIconLayout::Selection moved;
        for (const auto origin : selected) {
          moved.insert(origin + *released.offset);
        }
        if (target != this) {
          invalidate();
          target->invalidate();
          target->selected = std::move(moved);
          return;
        }
        for (auto& tile : tiles) {
          if (selected.contains(tile.cell)) {
            tile.cell = tile.cell + *released.offset;
          }
        }
        selected = std::move(moved);
        placeTiles();
      } else if (!released.dragging && cell && cell == released.source) {
        switch (released.click) {
        case Click::Activate:
          selected = {*cell};
          activate(owner.m_folder.files()[positions.slots().at(*cell)]);
          break;
        case Click::KeepSelected:
          break;
        case Click::Deselect:
          selected.erase(*cell);
          break;
        }
      } else {
        lastClick.clear();
      }
    }
    hovered = cell;
    paint();
  }

  void pointer(const PointerEvent& event, Source source) {
    const bool background = source == Source::Background;
    if (cellWidth == 0 || (background && !press && event.type != PointerEvent::Type::Button)) {
      return;
    }
    const auto x = static_cast<float>(event.sx - (background ? originX : 0));
    const auto y = static_cast<float>(event.sy - (background ? originY : 0));
    switch (event.type) {
    case PointerEvent::Type::Enter:
    case PointerEvent::Type::Motion:
      motion(x, y);
      break;
    case PointerEvent::Type::Leave:
      hovered.reset();
      // The data device takes over motion. Repainting at zero offset here snaps the group back for a frame.
      if (press && press->systemDrag) {
        return;
      }
      endPress();
      lastClick.clear();
      paint();
      break;
    case PointerEvent::Type::Button:
      if (event.button == BTN_LEFT) {
        button(event.pressed, x, y, background ? std::nullopt : hit(x, y), event.touch ? 0 : event.serial);
      } else {
        lastClick.clear();
      }
      break;
    case PointerEvent::Type::Axis:
      if (!press && positions.maxScroll() > 0 && event.axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        scroll += event.axisLines != 0 ? event.axisLines : static_cast<float>(event.axisValue) / 40;
        const int steps = static_cast<int>(scroll);
        scroll -= static_cast<float>(steps);
        const int next = std::clamp(column + steps, 0, positions.maxScroll());
        if (next != column) {
          column = next;
          invalidate();
        }
      }
      break;
    }
  }
};

DesktopIcons::DesktopIcons(WaylandConnection& wayland, RenderContext& renderer, ConfigService& config, const Bar& bar)
    : m_wayland(wayland), m_renderer(renderer), m_config(config), m_bar(bar), m_folder([this] {
        m_previews.reconcile(m_folder.files(), m_renderer.asyncTextureCache());
        syncGrids();
        requestLayout();
      }),
      m_previews([this] { requestRedraw(); }) {}

DesktopIcons::~DesktopIcons() = default;

void DesktopIcons::reconcile() {
  m_folder.configure(m_config.config().desktopIcons.enabled, i18n::Service::instance().requestedLanguage());
  syncGrids();
}

void DesktopIcons::syncGrids() {
  const auto& config = m_config.config().desktopIcons;
  const auto& outputs = m_wayland.outputs();
  if (m_folder.files().empty() || outputs.empty()) {
    m_grids.clear();
    if (!config.enabled) {
      m_layout.reset();
    }
    return;
  }
  if (!m_layout) {
    m_layout = std::make_unique<DesktopIconLayout>(positionFile());
  }
  const auto obsolete = [&](const auto& entry) {
    return outputs.find(entry.first) == nullptr || !entry.second->surface.isRunning();
  };
  if (std::ranges::any_of(m_grids, obsolete)) {
    // End pointer grabs before removing either end of a cross-display drag.
    requestLayout();
    std::erase_if(m_grids, obsolete);
  }

  const auto& changes = m_config.lastChange();
  std::vector<std::string> connected;
  for (const auto& output : outputs) {
    if (!desktop_output::usableOutput(output)) {
      continue;
    }
    auto& grid = m_grids[output.output];
    if (!grid) {
      grid = std::make_unique<Grid>(*this, output);
      auto& surface = grid->surface;
      surface.setRenderContext(&m_renderer);
      surface.setConfigureCallback([this, view = grid.get()](std::uint32_t width, std::uint32_t height) {
        // Raising the menu's parent can reconfigure every layer without resizing the grid.
        // Keep the selection and any ongoing drag when the geometry is unchanged.
        if (!view->root
            || view->root->width() != static_cast<float>(width)
            || view->root->height() != static_cast<float>(height)) {
          requestLayout();
        }
      });
      surface.setPrepareFrameCallback([view = grid.get()](bool, bool needsLayout) {
        if (needsLayout) {
          view->layout();
        } else {
          auto& renderer = view->surface.renderTarget().renderer();
          for (const auto& tile : view->tiles) {
            tile.updatePreview(renderer);
          }
          for (const auto& tile : view->previewTiles) {
            tile.updatePreview(renderer);
          }
        }
      });
      if (!surface.initialize(output.output)) {
        kLog.warn("could not create desktop icon surface for '{}'", output.connectorName);
        m_grids.erase(output.output);
        continue;
      }
    }
    connected.push_back(output.connectorName);
  }
  if (m_layout->setOutputs(std::move(connected), config.output)
      || changes.bars
      || changes.shell
      || changes.desktopIcons) {
    requestLayout();
  }
}

void DesktopIcons::requestLayout() {
  for (auto& [output, grid] : m_grids) {
    grid->invalidate();
  }
}

void DesktopIcons::requestRedraw() {
  for (auto& [output, grid] : m_grids) {
    grid->surface.requestRedraw();
  }
}

bool DesktopIcons::onPointerEvent(const PointerEvent& event) {
  auto* surface = event.surface ? event.surface : m_wayland.lastPointerSurface();
  for (auto& [output, grid] : m_grids) {
    if (grid->surface.wlSurface() == surface) {
      if (event.type == PointerEvent::Type::Enter) {
        m_wayland.setCursorShape(event.serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
      }
      grid->pointer(event, Grid::Source::Icon);
      return true;
    }
  }
  return false;
}

void DesktopIcons::onBackgroundPointerEvent(wl_output* output, const PointerEvent& event) {
  if (const auto it = m_grids.find(output); it != m_grids.end()) {
    it->second->pointer(event, Grid::Source::Background);
  }
}

std::optional<FileDrag::Point> DesktopIcons::dropPoint(wl_surface* surface, float x, float y) const {
  for (const auto& [output, grid] : m_grids) {
    if (grid->surface.wlSurface() == surface) {
      return FileDrag::Point{output, x + static_cast<float>(grid->originX), y + static_cast<float>(grid->originY)};
    }
  }
  return std::nullopt;
}

void DesktopIcons::previewDrag(std::optional<FileDrag::Point> point) {
  for (auto& [output, grid] : m_grids) {
    if (!grid->press || !grid->press->systemDrag) {
      continue;
    }
    const auto& outputs = m_wayland.outputs();
    const auto* from = outputs.find(output);
    const auto* to = point ? outputs.find(point->output) : nullptr;
    if (from && to) {
      grid->motion(
          point->x + static_cast<float>(to->logicalX - from->logicalX - grid->originX),
          point->y + static_cast<float>(to->logicalY - from->logicalY - grid->originY)
      );
    } else {
      auto& press = *grid->press;
      if (press.destination && press.destination != grid.get()) {
        press.destination->clearPreview();
      }
      press.destination = nullptr;
      press.offset.reset();
      grid->paint();
    }
    return;
  }
}

void DesktopIcons::endDrag(bool dropped) {
  for (auto& [output, grid] : m_grids) {
    if (!grid->press || !grid->press->systemDrag) {
      continue;
    }
    if (dropped) {
      grid->button(false, 0, 0, std::nullopt, 0);
    } else {
      grid->endPress();
      grid->paint();
    }
    return;
  }
}

bool DesktopIcons::hasPointerPress() const {
  return std::ranges::any_of(m_grids, [](const auto& entry) { return entry.second->press.has_value(); });
}

bool DesktopIcons::canArrange(wl_output* output) const {
  const auto it = m_grids.find(output);
  return !m_config.config().desktopIcons.locked
      && it != m_grids.end()
      && it->second->cellWidth > 0
      && !it->second->positions.slots().empty()
      && !hasPointerPress();
}

void DesktopIcons::arrangeByName(wl_output* output) {
  if (!canArrange(output)) {
    return;
  }
  auto& grid = *m_grids.at(output);
  m_layout->arrangeByName(grid.positions, m_folder.files());
  grid.column = 0;
  grid.invalidate();
}

void DesktopIcons::navigate(wl_output* output, KeybindAction action) {
  const auto it = m_grids.find(output);
  if (it == m_grids.end() || it->second->press || it->second->cellWidth == 0) {
    return;
  }
  auto& grid = *it->second;
  grid.clearOtherDisplays();
  grid.lastClick.clear();
  const auto before = grid.column;
  grid.positions.navigate(action, grid.selected, grid.column, Style::rtl());
  if (before != grid.column) {
    grid.surface.requestLayout();
  } else {
    grid.paint();
  }
}

std::optional<DesktopIconSelection> DesktopIcons::keyboardSelection(wl_output* output) {
  const auto it = m_grids.find(output);
  if (it == m_grids.end() || it->second->press || it->second->selected.empty() || it->second->cellWidth == 0) {
    return std::nullopt;
  }
  auto& grid = *it->second;
  grid.lastClick.clear();
  // Select All can include columns scrolled off the display.
  const auto first = grid.selected.lower_bound({grid.column, 0});
  const auto cell = first == grid.selected.end() ? *grid.selected.begin() : *first;
  const auto rect = InputRect::fromLayout(grid.frame(cell));
  return grid.selection(cell, {rect.x, rect.y, rect.width, rect.height});
}

std::optional<DesktopIconSelection> DesktopIcons::selectForMenu(const PointerEvent& event) {
  auto* surface = event.surface ? event.surface : m_wayland.lastPointerSurface();
  for (auto& [output, grid] : m_grids) {
    if (grid->surface.wlSurface() != surface || grid->press) {
      continue;
    }
    const auto cell = grid->hit(static_cast<float>(event.sx), static_cast<float>(event.sy));
    if (!cell) {
      return std::nullopt;
    }
    grid->select(cell);
    grid->lastClick.clear();
    grid->paint();
    return grid->selection(*cell, {static_cast<int>(event.sx), static_cast<int>(event.sy)});
  }
  return std::nullopt;
}

void DesktopIcons::open(wl_output* output, std::vector<DesktopFile> files) {
  const auto it = m_grids.find(output);
  if (it == m_grids.end()) {
    return;
  }
  // Requesting a token can dispatch Wayland events and replace the grid.
  DeferredCall::callLater([weak = std::weak_ptr(it->second->lifetime), source = it->second->surface.wlSurface(),
                           &wayland = m_wayland, &config = m_config, files = std::move(files)] {
    for (const auto& file : files) {
      if (weak.expired()) {
        break;
      }
      auto token = wayland.requestActivationToken(source);
      if (!weak.expired() && !openFile(file, config, std::move(token))) {
        openFailed(file.name);
      }
    }
  });
}

void DesktopIcons::created(wl_output* output, int x, int y, std::span<const std::filesystem::path> paths) {
  const auto* info = m_wayland.outputs().find(output);
  if (!info || paths.empty() || !m_config.config().desktopIcons.enabled) {
    return;
  }
  if (!m_layout) {
    m_layout = std::make_unique<DesktopIconLayout>(positionFile());
  }
  m_layout->created(paths, info->connectorName, x, y);
  requestLayout();
}

void DesktopIcons::renamed(const std::filesystem::path& from, const std::filesystem::path& to, DesktopIconCell cell) {
  if (m_layout) {
    m_layout->renamed(from, to, cell);
    // The folder watcher usually refreshes after this callback. Avoid laying out the old name in the meantime.
    if (std::ranges::contains(m_folder.files(), to, &DesktopFile::path)) {
      requestLayout();
    }
  }
}
