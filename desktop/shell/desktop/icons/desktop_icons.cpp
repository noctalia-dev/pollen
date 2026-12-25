#include "shell/desktop/icons/desktop_icons.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "icons/icon_resolver.h"
#include "net/url_open.h"
#include "render/core/renderer.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "shell/bar/bar.h"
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

  bool openFile(const DesktopFile& file, const ConfigService& config, std::string token) {
    if (!file.isLauncher()) {
      return net::openFile(file.path, token);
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

  std::unique_ptr<Box> fileTile(
      const DesktopFile& file, const std::string& icon, float size, float width, float height, Renderer& renderer
  ) {
    auto tile = ui::box({.styleRadius = Style::radiusLg, .width = width, .height = height});
    applyItemState(*tile, {});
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
      tile->addChild(std::move(image));
    }
    tile->addChild(std::move(fallback));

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
    auto caption = ui::box({
        .fill = colorSpecFromRole(ColorRole::Surface, 0.85F),
        .styleRadius = Style::radiusMd,
        .width = label->width() + 2 * Style::spaceXs,
        .height = label->height() + Style::spaceXs,
    });
    caption->setPosition((width - caption->width()) / 2, size + Style::spaceSm);
    label->setPosition(Style::spaceXs, Style::spaceXs / 2);
    caption->addChild(std::move(label));
    tile->addChild(std::move(caption));
    return tile;
  }
} // namespace

struct DesktopIcons::Grid {
  using Cell = DesktopIconCell;
  enum class Source { Icon, Background };

  struct Tile {
    Cell cell;
    Box* box;
    Box* target;
  };

  struct Press {
    float x;
    float y;
    std::optional<Cell> source;
    bool dragging = false;
    Cell offset;
  };

  DesktopIcons& owner;
  wl_output* output;
  DesktopIconSize size;
  LayoutRect bounds;
  int originX = 0;
  int originY = 0;
  IconResolver icons;
  DesktopIconLayout positions{positionFile()};
  LayerSurface surface;
  std::unique_ptr<Node> root;
  std::vector<Tile> tiles;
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

  Grid(DesktopIcons& desktop, wl_output* target, DesktopIconSize option)
      : owner(desktop), output(target), size(option),
        surface(
            owner.m_wayland,
            {
                .nameSpace = "pollen-desktop-icons",
                .layer = LayerShellLayer::Bottom,
                .anchor =
                    LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
                .exclusiveZone = 0,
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
    // Requesting a token can dispatch Wayland events and replace the grid.
    DeferredCall::callLater([weak = std::weak_ptr(lifetime), source = surface.wlSurface(), &wayland = owner.m_wayland,
                             &config = owner.m_config, file] {
      if (weak.expired()) {
        return;
      }
      auto token = wayland.requestActivationToken(source);
      if (!weak.expired() && !openFile(file, config, std::move(token))) {
        kLog.warn("could not open '{}'", file.path.string());
      }
    });
  }

  LayoutRect frame(const Tile& tile, Cell offset = {}) const {
    const auto cell = tile.cell + offset;
    const float start = static_cast<float>(cell.column - column) * cellWidth;
    const float left = bounds.x + (Style::rtl() ? bounds.width - start - cellWidth : start);
    return {
        .x = left + std::round((cellWidth - tile.box->width()) / 2),
        .y = bounds.y + static_cast<float>(cell.row) * cellHeight,
        .width = tile.box->width(),
        .height = tile.box->height(),
    };
  }

  void placeTiles() {
    std::vector<InputRect> regions;
    for (const auto& tile : tiles) {
      const auto rect = frame(tile);
      tile.box->setPosition(rect.x, rect.y);
      regions.push_back(InputRect::fromLayout(rect));
    }
    surface.setInputRegion(regions);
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
    const auto extent = iconSize(size);
    const int pixels = static_cast<int>(std::ceil(extent * surface.effectiveBufferScale()));
    cellWidth = std::max(extent + 4 * Style::spaceLg, std::ceil(96 * context.textScale()));
    const float lines = std::ranges::any_of(files, &DesktopFile::isLauncher) ? 2.0F : 1.0F;
    cellHeight = extent + 3 * Style::spaceSm + std::ceil(Style::fontSizeCaption * 1.5F * lines * context.textScale());
    const int rows = std::max(1, static_cast<int>(bounds.height / cellHeight));
    const int columns = std::max(1, static_cast<int>(bounds.width / cellWidth));
    positions.arrange(files, columns, rows);
    column = std::clamp(column, 0, positions.maxScroll());
    auto scene = ui::node({.width = width, .height = height});
    press.reset();
    selected.clear();
    hovered.reset();
    tiles.clear();
    const float tileWidth = cellWidth - Style::spaceMd;
    const float tileHeight = cellHeight - Style::spaceMd;
    const auto& slots = positions.slots();
    for (auto it = slots.lower_bound({column, 0}); it != slots.end() && it->first.column < column + columns; ++it) {
      const auto& [cell, index] = *it;
      const auto& file = files[index];
      auto tile = fileTile(file, resolveIcon(icons, file, pixels), extent, tileWidth, tileHeight, renderer);
      auto target =
          ui::box({.styleRadius = Style::radiusLg, .width = tileWidth, .height = tileHeight, .opacity = 0.0F});
      applyItemState(*target, {.dropTarget = true});
      tiles.push_back({cell, tile.get(), target.get()});
      scene->addChild(std::move(target));
      scene->addChild(std::move(tile));
    }
    placeTiles();
    scene->addChild(
        ui::box({
            .out = &lasso,
            .fill = colorSpecFromRole(ColorRole::Primary, 0.12F),
            .border = colorSpecFromRole(ColorRole::Primary),
            .opacity = 0.0F,
        })
    );
    scene->layout(renderer);
    surface.setSceneRoot(scene.get());
    root = std::move(scene);
  }

  std::optional<Cell> hit(float x, float y) const {
    for (const auto& tile : tiles) {
      if (tile.box->containsScenePoint(x, y)) {
        return tile.cell;
      }
    }
    return std::nullopt;
  }

  void paint(float dx = 0, float dy = 0) {
    const bool dragging = press && press->dragging;
    lasso->setOpacity(dragging && !press->source ? 1.0F : 0.0F);
    for (const auto& tile : tiles) {
      const bool chosen = selected.contains(tile.cell);
      const bool moving = dragging && press->source && chosen;
      applyItemState(
          *tile.box,
          {
              .chosen = chosen,
              .hovered = !dragging && hovered == tile.cell,
              .pressed = !dragging && press && press->source == tile.cell,
          }
      );
      tile.box->setTranslate(moving ? dx : 0, moving ? dy : 0);
      tile.box->setZIndex(moving ? 2 : 0);
      tile.box->setOpacity(moving ? 0.8F : 1.0F);
      tile.target->setOpacity(moving ? 1.0F : 0.0F);
      if (moving) {
        const auto rect = frame(tile, press->offset);
        tile.target->setPosition(rect.x, rect.y);
      }
    }
    surface.requestRedraw();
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
    press->dragging = true;
    lastClick.clear();
    if (press->source) {
      press->offset = positions.snap(selected, column, Style::rtl() ? -dx : dx, dy, cellWidth, cellHeight);
    } else {
      const auto [left, right] = std::minmax(press->x, x);
      const auto [top, bottom] = std::minmax(press->y, y);
      lasso->setPosition(left, top);
      lasso->setFrameSize(right - left, bottom - top);
      selected.clear();
      for (const auto& tile : tiles) {
        const auto rect = frame(tile);
        if (rect.x < right && rect.x + rect.width > left && rect.y < bottom && rect.y + rect.height > top) {
          selected.insert(tile.cell);
        }
      }
    }
    paint(dx, dy);
  }

  void button(bool down, float x, float y, std::optional<Cell> cell) {
    if (down) {
      press = Press{.x = x, .y = y, .source = cell};
      if (!cell) {
        selected.clear();
        lastClick.clear();
      } else if (!selected.contains(*cell)) {
        selected = {*cell};
      }
    } else if (press) {
      const auto released = *press;
      press.reset();
      if (released.dragging && released.source && positions.move(owner.m_folder.files(), selected, released.offset)) {
        DesktopIconLayout::Selection moved;
        for (auto& tile : tiles) {
          if (selected.contains(tile.cell)) {
            tile.cell = tile.cell + released.offset;
            moved.insert(tile.cell);
          }
        }
        selected = std::move(moved);
        placeTiles();
      } else if (!released.dragging && cell && cell == released.source) {
        selected = {*cell};
        activate(owner.m_folder.files()[positions.slots().at(*cell)]);
      } else {
        lastClick.clear();
      }
    }
    hovered = cell;
    paint();
  }

  void pointer(const PointerEvent& event, Source source) {
    const bool background = source == Source::Background;
    if (tiles.empty() || (background && !press && event.type != PointerEvent::Type::Button)) {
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
      press.reset();
      lastClick.clear();
      paint();
      break;
    case PointerEvent::Type::Button:
      if (event.button == BTN_LEFT) {
        button(event.pressed, x, y, background ? std::nullopt : hit(x, y));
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
          owner.requestLayout();
        }
      }
      break;
    }
  }
};

DesktopIcons::DesktopIcons(WaylandConnection& wayland, RenderContext& renderer, ConfigService& config, const Bar& bar)
    : m_wayland(wayland), m_renderer(renderer), m_config(config), m_bar(bar), m_folder([this] {
        syncGrid();
        requestLayout();
      }) {}

DesktopIcons::~DesktopIcons() = default;

void DesktopIcons::reconcile() {
  m_folder.configure(m_config.config().desktopIcons.enabled, i18n::Service::instance().requestedLanguage());
  syncGrid();
}

void DesktopIcons::syncGrid() {
  const auto& config = m_config.config().desktopIcons;
  const auto& outputs = m_wayland.outputs();
  if (m_folder.files().empty() || outputs.empty()) {
    m_grid.reset();
    return;
  }
  const auto preferred = std::ranges::find(outputs, config.output, &WaylandOutput::connectorName);
  auto* output = (preferred == outputs.end() ? outputs.front() : *preferred).output;
  if (m_grid && m_grid->output == output && m_grid->surface.isRunning()) {
    if (m_grid->size != config.size || m_config.lastChange().bars || m_config.lastChange().shell) {
      m_grid->size = config.size;
      requestLayout();
    }
    return;
  }

  m_grid = std::make_unique<Grid>(*this, output, config.size);
  auto& surface = m_grid->surface;
  surface.setRenderContext(&m_renderer);
  surface.setConfigureCallback([this](std::uint32_t, std::uint32_t) { requestLayout(); });
  surface.setPrepareFrameCallback([this](bool, bool needsLayout) {
    if (needsLayout) {
      m_grid->layout();
    }
  });
  if (!surface.initialize(output)) {
    kLog.warn("could not create desktop icon surface");
    m_grid.reset();
  }
}

void DesktopIcons::requestLayout() {
  if (m_grid) {
    // Retire indices immediately when a folder scan replaces the file list.
    m_grid->tiles.clear();
    m_grid->lastClick.clear();
    m_grid->surface.requestLayout();
  }
}

void DesktopIcons::requestRedraw() {
  if (m_grid) {
    m_grid->surface.requestRedraw();
  }
}

bool DesktopIcons::onPointerEvent(const PointerEvent& event) {
  auto* surface = event.surface ? event.surface : m_wayland.lastPointerSurface();
  if (!m_grid || m_grid->surface.wlSurface() != surface) {
    return false;
  }
  if (event.type == PointerEvent::Type::Enter) {
    m_wayland.setCursorShape(event.serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
  }
  m_grid->pointer(event, Grid::Source::Icon);
  return true;
}

void DesktopIcons::onBackgroundPointerEvent(wl_output* output, const PointerEvent& event) {
  if (!m_grid) {
    return;
  }
  if (m_grid->output == output) {
    m_grid->pointer(event, Grid::Source::Background);
  } else if (
      event.type == PointerEvent::Type::Button && event.pressed && event.button == BTN_LEFT && !m_grid->selected.empty()
  ) {
    m_grid->selected.clear();
    m_grid->paint();
  }
}
