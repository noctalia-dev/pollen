#include "shell/desktop/icons/desktop_icons.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "icons/icon_resolver.h"
#include "net/url_open.h"
#include "render/core/renderer.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "render/scene/input_dispatcher.h"
#include "shell/wayland/layer_surface.h"
#include "system/desktop_entry_launch.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/style.h"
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
        .maxWidth = width - 2 * Style::spaceSm,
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
  wl_output* output;
  DesktopIconSize size;
  IconResolver icons;
  LayerSurface surface;
  std::unique_ptr<Node> root;
  InputDispatcher input;
  std::shared_ptr<int> lifetime = std::make_shared<int>(0);
  std::filesystem::path lastClick;
  std::chrono::steady_clock::time_point lastClickTime;
  int column = 0;
  int maxColumn = 0;
  float scroll = 0;

  Grid(WaylandConnection& wayland, wl_output* target, DesktopIconSize option)
      : output(target), size(option),
        surface(
            wayland,
            {
                .nameSpace = "pollen-desktop-icons",
                .layer = LayerShellLayer::Bottom,
                .anchor =
                    LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
                .exclusiveZone = 0,
            }
        ) {
    input.setCursorShapeCallback([&wayland](std::uint32_t serial, std::uint32_t shape) {
      wayland.setCursorShape(serial, shape);
    });
  }

  void activate(WaylandConnection& wayland, const ConfigService& config, const DesktopFile& file) {
    const auto now = std::chrono::steady_clock::now();
    if (lastClick != file.path || now - lastClickTime > std::chrono::milliseconds(400)) {
      lastClick = file.path;
      lastClickTime = now;
      return;
    }
    lastClick.clear();
    // Requesting a token can dispatch Wayland events and replace the grid.
    DeferredCall::callLater([weak = std::weak_ptr(lifetime), source = surface.wlSurface(), &wayland, &config, file] {
      if (weak.expired()) {
        return;
      }
      auto token = wayland.requestActivationToken(source);
      if (!weak.expired() && !openFile(file, config, std::move(token))) {
        kLog.warn("could not open '{}'", file.path.string());
      }
    });
  }

  void layout(
      WaylandConnection& wayland, RenderContext& context, const ConfigService& config,
      const std::vector<DesktopFile>& files
  ) {
    context.makeCurrent(surface.renderTarget());
    Renderer& renderer = surface.renderTarget().renderer();
    const auto width = static_cast<float>(surface.width());
    const auto height = static_cast<float>(surface.height());
    const auto extent = iconSize(size);
    const int pixels = static_cast<int>(std::ceil(extent * surface.effectiveBufferScale()));
    const float cellWidth = std::max(extent + 4 * Style::spaceLg, std::ceil(96 * context.textScale()));
    const float lines = std::ranges::any_of(files, &DesktopFile::isLauncher) ? 2.0F : 1.0F;
    const float cellHeight =
        extent + 3 * Style::spaceSm + std::ceil(Style::fontSizeCaption * 1.5F * lines * context.textScale());
    const int rows = std::max(1, static_cast<int>((height - 2 * Style::spaceSm) / cellHeight));
    const int columns = std::max(1, static_cast<int>((width - 2 * Style::spaceSm) / cellWidth));
    maxColumn = std::max(0, (static_cast<int>(files.size()) + rows - 1) / rows - columns);
    column = std::clamp(column, 0, maxColumn);
    auto scene = ui::node({.width = width, .height = height});
    std::vector<InputRect> regions;
    const auto first = static_cast<std::size_t>(column * rows);
    const auto end = std::min(files.size(), first + static_cast<std::size_t>(rows * columns));
    for (auto i = first; i < end; ++i) {
      const auto& file = files[i];
      const int index = static_cast<int>(i - first);
      const float offset = Style::spaceSm + static_cast<float>(index / rows) * cellWidth;
      const LayoutRect rect{
          .x = Style::rtl() ? width - offset - cellWidth + Style::spaceXs : offset,
          .y = Style::spaceSm + static_cast<float>(index % rows) * cellHeight,
          .width = cellWidth - Style::spaceXs,
          .height = cellHeight - Style::spaceXs,
      };
      auto tile = fileTile(file, resolveIcon(icons, file, pixels), extent, rect.width, rect.height, renderer);
      tile->setPosition(rect.x, rect.y);
      addActionOverlay(*tile, [this, &wayland, &config, file] { activate(wayland, config, file); }, {.style = {}});
      scene->addChild(std::move(tile));
      regions.push_back(InputRect::fromLayout(rect));
    }
    scene->layout(renderer);
    input.setSceneRoot(nullptr);
    surface.setSceneRoot(scene.get());
    root = std::move(scene);
    input.setSceneRoot(root.get());
    surface.setInputRegion(regions);
  }
};

DesktopIcons::DesktopIcons(WaylandConnection& wayland, RenderContext& renderer, ConfigService& config)
    : m_wayland(wayland), m_renderer(renderer), m_config(config), m_folder([this] {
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
    if (m_grid->size != config.size) {
      m_grid->size = config.size;
      requestLayout();
    }
    return;
  }

  m_grid = std::make_unique<Grid>(m_wayland, output, config.size);
  auto& surface = m_grid->surface;
  surface.setRenderContext(&m_renderer);
  surface.setConfigureCallback([this](std::uint32_t, std::uint32_t) { requestLayout(); });
  surface.setPrepareFrameCallback([this](bool, bool needsLayout) {
    if (needsLayout) {
      m_grid->layout(m_wayland, m_renderer, m_config, m_folder.files());
    }
  });
  if (!surface.initialize(output)) {
    kLog.warn("could not create desktop icon surface");
    m_grid.reset();
  }
}

void DesktopIcons::requestLayout() {
  if (m_grid) {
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
  auto& grid = *m_grid;
  const auto x = static_cast<float>(event.sx);
  const auto y = static_cast<float>(event.sy);
  switch (event.type) {
  case PointerEvent::Type::Enter:
    grid.input.pointerEnter(x, y, event.serial);
    break;
  case PointerEvent::Type::Leave:
    grid.input.pointerLeave();
    grid.lastClick.clear();
    break;
  case PointerEvent::Type::Motion:
    grid.input.pointerMotion(x, y, event.serial);
    break;
  case PointerEvent::Type::Button:
    if (event.button != BTN_LEFT) {
      grid.lastClick.clear();
    }
    grid.input.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
    break;
  case PointerEvent::Type::Axis:
    if (grid.maxColumn > 0 && event.axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
      grid.scroll += event.axisLines != 0 ? event.axisLines : static_cast<float>(event.axisValue) / 40;
      const int steps = static_cast<int>(grid.scroll);
      grid.scroll -= static_cast<float>(steps);
      const int next = std::clamp(grid.column + steps, 0, grid.maxColumn);
      if (next != grid.column) {
        grid.column = next;
        requestLayout();
      }
    }
    break;
  }
  return true;
}
