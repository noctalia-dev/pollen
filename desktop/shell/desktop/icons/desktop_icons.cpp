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
#include "render/animation/animation_manager.h"
#include "render/core/renderer.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "shell/bar/bar.h"
#include "shell/desktop/desktop_output.h"
#include "shell/desktop/icons/desktop_group_panel.h"
#include "shell/desktop/icons/desktop_icon_layout.h"
#include "shell/desktop/icons/desktop_icon_tile.h"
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

  using desktop_icon::iconSize;
  using desktop_icon::resolveIcon;
  using desktop_icon::Tile;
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
    bool containsGroup = false;
    std::optional<Cell> candidate;
    bool armed = false;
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
  desktop_icon::GroupMotion groupMotion;
  AnimationManager animations;
  LayerSurface surface;
  Timer groupTimer;
  std::unique_ptr<Node> cue;
  std::unique_ptr<Node> root;
  desktop_icon::TileLayer layer;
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
    for (const auto& tile : layer.tiles) {
      const auto rect = frame(tile.cell);
      tile.box->setPosition(rect.x, rect.y);
    }
    layer.updateInputRegion(surface);
  }

  Tile createTile(Node& scene, Cell cell, std::size_t index) {
    const auto& file = owner.m_folder.files()[index];
    const auto& config = owner.m_config.config().desktopIcons;
    const auto extent = iconSize(config.size);
    const int pixels = static_cast<int>(std::ceil(extent * surface.effectiveBufferScale()));
    const auto rect = frame(cell);
    if (const auto* group = owner.m_layout->group(file.path)) {
      return desktop_icon::groupTile(
          scene, cell, *group, owner.m_folder.files(), icons, extent, rect.width, rect.height, config.insertHint,
          surface.renderTarget().renderer()
      );
    }
    return desktop_icon::fileTile(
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

  const DesktopFile& fileAt(Cell cell) const { return owner.m_folder.files()[positions.slots().at(cell)]; }

  void cancelGrouping() {
    groupTimer.stop();
    if (!press) {
      return;
    }
    if (press->armed) {
      auto& grid = *press->destination;
      grid.surface.setOverlayNode(grid.preview.get());
      grid.cue.reset();
      grid.surface.requestRedraw();
    }
    press->candidate.reset();
    press->armed = false;
  }

  void showGroupPreview(Cell cell, const Grid& source) {
    const auto& path = fileAt(cell).path;
    const auto* group = owner.m_layout->group(path);
    auto contents = group ? *group : DesktopIconGroup{i18n::tr("desktop-menu.group-name"), {path}};
    for (auto item : source.selected) {
      contents.members.push_back(source.fileAt(item).path);
    }

    owner.m_renderer.makeCurrent(surface.renderTarget());
    auto& renderer = surface.renderTarget().renderer();
    cue = ui::node({.width = root->width(), .height = root->height()});
    const auto rect = frame(cell);
    auto tile = desktop_icon::groupTile(
        *cue, cell, contents, owner.m_folder.files(), icons, iconSize(owner.m_config.config().desktopIcons.size),
        rect.width, rect.height, false, renderer
    );
    tile.paint({.chosen = true, .dropTarget = true});
    tile.box->setPosition(rect.x, rect.y);
    cue->setAnimationManager(&animations);
    cue->layout(renderer);
    cue->setInvalidationCallback([this](NodeInvalidation) { surface.requestRedraw(); });
    surface.setOverlayNode(cue.get());
    desktop_icon::animatePreview(animations, tile, group ? group->members.size() : 1);
    surface.requestRedraw();
  }

  void watchTarget(float x, float y) {
    if (press->containsGroup) {
      return;
    }
    auto& dest = *press->destination;
    const auto candidate = dest.layer.hit(x, y, &dest == this ? &selected : nullptr);
    if (press->candidate == candidate) {
      return;
    }
    cancelGrouping();
    if (!candidate) {
      return;
    }
    press->candidate = candidate;
    groupTimer.start(std::chrono::milliseconds(400), [this] {
      press->armed = true;
      press->destination->showGroupPreview(*press->candidate, *this);
      paint();
    });
  }

  void endPress() {
    cancelGrouping();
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
    layer = {};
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
    layer = {};
    const auto& slots = positions.slots();
    for (auto it = slots.lower_bound({column, 0}); it != slots.end() && it->first.column < column + columns; ++it) {
      layer.tiles.push_back(createTile(*scene, it->first, it->second));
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
    scene->setAnimationManager(&animations);
    scene->layout(renderer);
    for (const auto& tile : layer.tiles) {
      groupMotion.play(animations, tile, fileAt(tile.cell).path);
    }
    groupMotion = {};
    surface.setSceneRoot(scene.get());
    root = std::move(scene);
    if (!selected.empty()) {
      paint();
    }
  }

  std::optional<Cell> singleSelection() const {
    return selected.size() == 1 && !(press && press->dragging) ? std::optional(*selected.begin()) : std::nullopt;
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
    for (const auto& tile : layer.tiles) {
      const bool chosen = selected.contains(tile.cell);
      const bool moving = dragging && press->source && chosen && (!press->systemDrag || press->destination);
      // Selection starts on press. Keep its fill steady through drag, drop and pointer re-entry.
      tile.paint({.chosen = chosen, .hovered = !chosen && !dragging && hovered == tile.cell});
      tile.box->setOpacity(moving && press->armed ? 0.0F : 1.0F);
      if (moving || tile.box->zIndex() == 2) {
        tile.box->setTranslate(moving ? dx : 0, moving ? dy : 0);
      }
      tile.box->setZIndex(moving ? 2 : (chosen ? 1 : 0));
      paintHint(tile, moving && !press->armed && press->destination == this ? press->offset : std::nullopt);
    }
    if (layer.selection != singleSelection()) {
      surface.requestUpdateOnly();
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
    if (press->destination != destination) {
      cancelGrouping();
      if (press->destination && press->destination != this) {
        press->destination->clearPreview();
      }
    }
    press->destination = destination;
    press->offset.reset();
    if (!destination || destination->cellWidth == 0) {
      return;
    }
    watchTarget(
        static_cast<float>(globalX - to->logicalX - destination->originX),
        static_cast<float>(globalY - to->logicalY - destination->originY)
    );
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
      const auto cell = layer.hit(x, y);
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
    if (!press->dragging && press->source) {
      press->containsGroup = std::ranges::any_of(selected, [this](Cell cell) {
        return owner.m_layout->group(fileAt(cell).path) != nullptr;
      });
    }
    if (!press->dragging && press->source && press->serial && !press->containsGroup) {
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
      for (const auto& tile : layer.tiles) {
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
        if (!other->layer.tiles.empty()) {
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

  DesktopIconSelection selection(Cell anchor, const PointerEvent* pointer = nullptr) const {
    const auto rect = InputRect::fromLayout(frame(anchor));
    const PopupAnchorRect icon{rect.x + originX, rect.y + originY, rect.width, rect.height};
    // The menu follows the click. The group panel always opens beside the tile, including for Rename.
    const auto menu = pointer
        ? PopupAnchorRect{static_cast<int>(pointer->sx) + originX, static_cast<int>(pointer->sy) + originY}
        : icon;
    DesktopIconSelection result{.output = output, .menuAnchor = menu, .iconBounds = icon, .anchor = anchor};
    result.files.reserve(selected.size());
    for (const auto cell : selected) {
      const auto& file = fileAt(cell);
      if (const auto* group = owner.m_layout->group(file.path)) {
        // A virtual group must never send its first member to a file operation.
        result.files.clear();
        if (selected.size() == 1) {
          result.group = *group;
        }
        return result;
      }
      result.files.push_back(file);
    }
    return result;
  }

  void button(bool down, float x, float y, std::optional<Cell> cell, std::uint32_t serial) {
    if (down) {
      for (const auto& tile : layer.tiles) {
        animations.cancelForOwner(tile.box);
        tile.box->setScale(1);
        tile.box->setTranslate(0, 0);
      }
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
      if (released.armed
          && owner.m_layout->combine(
              owner.m_folder.files(), positions, selected, target->positions, *released.candidate,
              i18n::tr("desktop-menu.group-name")
          )) {
        target->groupMotion.cover = target->fileAt(*released.candidate).path;
        owner.requestLayout();
        return;
      }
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
        for (auto& tile : layer.tiles) {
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
          if (owner.m_layout->group(fileAt(*cell).path)) {
            owner.panel().open(selection(*cell));
          } else {
            activate(fileAt(*cell));
          }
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
        button(event.pressed, x, y, background ? std::nullopt : layer.hit(x, y), event.touch ? 0 : event.serial);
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
        m_panel->close();
        m_previews.reconcile(m_folder.files(), m_renderer.asyncTextureCache());
        syncGrids();
        requestLayout();
      }),
      m_previews([this] { requestRedraw(); }), m_panel(std::make_unique<DesktopGroupPanel>(*this)) {}

DesktopIcons::~DesktopIcons() = default;

void DesktopIcons::reconcile() {
  m_folder.configure(m_config.config().desktopIcons.enabled, i18n::Service::instance().requestedLanguage());
  syncGrids();
}

void DesktopIcons::syncGrids() {
  const auto& config = m_config.config().desktopIcons;
  const auto& outputs = m_wayland.outputs();
  if (m_folder.files().empty() || outputs.empty()) {
    m_panel->close();
    requestLayout();
    m_grids.clear();
    if (config.enabled && m_layout && m_folder.files().empty()) {
      m_layout->reconcileFiles({});
    }
    if (!config.enabled) {
      m_layout.reset();
    }
    return;
  }
  if (!m_layout) {
    m_layout = std::make_unique<DesktopIconLayout>(positionFile());
  }
  m_layout->reconcileFiles(m_folder.files());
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
      surface.setAnimationManager(&grid->animations);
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
          for (const auto& tile : view->layer.tiles) {
            tile.updatePreview(renderer);
          }
          for (const auto& tile : view->previewTiles) {
            tile.updatePreview(renderer);
          }
        }
        if (const auto cell = view->singleSelection(); view->root && view->layer.selection != cell) {
          view->layer.showName(*view->root, view->surface.renderTarget().renderer(), cell, view->bounds);
          view->layer.updateInputRegion(view->surface);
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
    m_panel->close();
    requestLayout();
  }
}

void DesktopIcons::requestLayout() {
  for (auto& [output, grid] : m_grids) {
    grid->invalidate();
  }
}

void DesktopIcons::requestRedraw() {
  m_panel->requestRedraw();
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
      grid->cancelGrouping();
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

void DesktopIcons::ungroup(const DesktopIconSelection& selection) {
  if (!m_layout || m_config.config().desktopIcons.locked || !selection.group || !m_layout->ungroup(*selection.group)) {
    return;
  }
  if (const auto it = m_grids.find(selection.output); it != m_grids.end()) {
    const auto rect = it->second->frame(selection.anchor);
    it->second->groupMotion = {
        .released = selection.group->members, .x = rect.x + rect.width / 2, .y = rect.y + rect.height / 2
    };
  }
  requestLayout();
}

void DesktopIcons::detach(const DesktopIconSelection& selection, std::size_t index, FileDrag::Point drop) {
  const auto& group = *selection.group;
  if (!m_layout->removeMember(group, index)) {
    return;
  }
  m_grids.at(selection.output)->groupMotion.cover = group.members[index == 0 ? 1 : 0];
  auto& grid = *m_grids.at(drop.output);
  grid.groupMotion.released = {group.members[index]};
  grid.groupMotion.x = drop.x - static_cast<float>(grid.originX);
  grid.groupMotion.y = drop.y - static_cast<float>(grid.originY);
  created(drop.output, static_cast<int>(drop.x), static_cast<int>(drop.y), {&group.members[index], 1});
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
  return grid.selection(cell);
}

std::optional<DesktopIconSelection> DesktopIcons::selectForMenu(const PointerEvent& event) {
  auto* surface = event.surface ? event.surface : m_wayland.lastPointerSurface();
  for (auto& [output, grid] : m_grids) {
    if (grid->surface.wlSurface() != surface || grid->press) {
      continue;
    }
    const auto cell = grid->layer.hit(static_cast<float>(event.sx), static_cast<float>(event.sy));
    if (!cell) {
      return std::nullopt;
    }
    grid->select(cell);
    if (std::ranges::any_of(grid->selected, [&](auto item) { return m_layout->group(grid->fileAt(item).path); })) {
      grid->selected = {*cell};
    }
    grid->lastClick.clear();
    grid->paint();
    return grid->selection(*cell, &event);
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
