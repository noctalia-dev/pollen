#include "shell/desktop/desktop_menu.h"

#include "config/config_service.h"
#include "core/log.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/commands.h"
#include "shell/desktop/desktop_widgets_controller.h"
#include "shell/desktop/icons/desktop_icons.h"
#include "shell/panel/panel_manager.h"
#include "shell/wayland/layer_shell.h"
#include "shell/wayland/layer_surface.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"
#include "xdg-shell-client-protocol.h"

#include <algorithm>
#include <linux/input-event-codes.h>
#include <utility>

namespace {
  constexpr Logger kLog("desktop-menu");
  enum class Action : std::int32_t { Wallpaper, Widgets, Icons, Displays, Settings };
} // namespace

DesktopMenu::DesktopMenu(
    WaylandConnection& wayland, RenderContext& renderer, ConfigService& config, PanelManager& panels,
    DesktopWidgetsController& widgets
)
    : m_wayland(wayland), m_config(config), m_panels(panels), m_widgets(widgets), m_menu(wayland, renderer) {}

DesktopMenu::~DesktopMenu() = default;

void DesktopMenu::onOutputChange() {
  m_menu.close();
  const auto& outputs = m_wayland.outputs();
  std::erase_if(m_inputs, [&outputs](const auto& entry) {
    return outputs.find(entry.first) == nullptr || !entry.second->isRunning();
  });

  // Surface stretches the shared pixel to its configured logical size with wp_viewporter.
  auto* pixel = m_wayland.extension<LayerShell>().transparentPixel();
  if (!pixel || !m_wayland.hasFractionalScale()) {
    kLog.warn("desktop input surface unavailable");
    return;
  }
  for (const auto& output : outputs) {
    if (!output.output || m_inputs.contains(output.output)) {
      continue;
    }
    auto input = std::make_unique<LayerSurface>(
        m_wayland,
        LayerSurfaceConfig{
            .nameSpace = "pollen-desktop-input",
            .layer = LayerShellLayer::Background,
            .anchor =
                LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
            .exclusiveZone = -1,
        }
    );
    input->setConfigureCallback([surface = input.get(), pixel](std::uint32_t, std::uint32_t) {
      auto* wl = surface->wlSurface();
      wl_surface_attach(wl, pixel, 0, 0);
      wl_surface_damage_buffer(wl, 0, 0, 1, 1);
      wl_surface_commit(wl);
    });
    input->setClosedCallback([this] { m_menu.close(); });
    if (input->initialize(output.output)) {
      m_inputs.emplace(output.output, std::move(input));
    }
  }
}

bool DesktopMenu::onPointerEvent(const PointerEvent& event, DesktopIcons& icons) {
  if (m_menu.onPointerEvent(event)) {
    return true;
  }
  auto* surface = event.surface ? event.surface : m_wayland.lastPointerSurface();
  for (const auto& [output, input] : m_inputs) {
    if (input->wlSurface() != surface) {
      continue;
    }
    if (!m_menu.isOpen() && !m_widgets.isEditing()) {
      icons.onBackgroundPointerEvent(output, event);
    }
    if (event.type == PointerEvent::Type::Enter) {
      m_wayland.setCursorShape(event.serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    } else if (event.type == PointerEvent::Type::Button && event.pressed) {
      if (m_menu.isOpen()) {
        m_menu.close();
      } else if (event.button == BTN_RIGHT && !m_widgets.isEditing()) {
        open(output, *input, event);
      }
    }
    return true;
  }
  return false;
}

void DesktopMenu::open(wl_output* output, LayerSurface& parent, const PointerEvent& event) {
  m_menu.setOnActivate([this, output](const ContextMenuControlEntry& entry) {
    switch (static_cast<Action>(entry.id)) {
    case Action::Wallpaper:
      m_panels.openPanel(std::string(pollen::desktop::ipc::cmd::wallpaperPanel), {.output = output});
      break;
    case Action::Widgets:
      m_widgets.enterEdit();
      break;
    case Action::Icons:
      if (!m_config.setOverride({"desktop_icons", "enabled"}, !m_config.config().desktopIcons.enabled)) {
        kLog.warn("could not update desktop icon visibility");
      }
      break;
    case Action::Displays:
      m_panels.openSettingsWindow("displays");
      break;
    case Action::Settings:
      m_panels.openSettingsWindow();
      break;
    }
  });

  // Umbriel stacks a layer popup with its parent. Raise only the transparent input surface
  // for the duration of the grab so a menu near a window edge can extend over the window.
  m_menu.open({
      .entries =
          {
              {.id = std::to_underlying(Action::Wallpaper),
               .label = i18n::tr("desktop-menu.wallpaper"),
               .glyph = "photo"},
              {.id = std::to_underlying(Action::Widgets),
               .label = i18n::tr("desktop-menu.widgets"),
               .enabled = m_config.config().desktopWidgets.enabled,
               .glyph = "layout-dashboard"},
              {.id = std::to_underlying(Action::Icons),
               .label = i18n::tr("desktop-menu.icons"),
               .glyph = m_config.config().desktopIcons.enabled ? "check" : ""},
              {.separator = true},
              {.id = std::to_underlying(Action::Displays),
               .label = i18n::tr("desktop-menu.displays"),
               .glyph = "device-desktop"},
              {.id = std::to_underlying(Action::Settings),
               .label = i18n::tr("desktop-menu.settings"),
               .glyph = "settings"},
          },
      .maxMenuWidth = Style::menuAutoMaxWidth,
      .anchor = {.x = static_cast<std::int32_t>(event.sx), .y = static_cast<std::int32_t>(event.sy)},
      .parent =
          {
              .attach = LayerShell::popupAttach(parent.layerSurface()),
              .output = output,
              .keyboardGrab =
                  [&parent] {
                    parent.setLayer(LayerShellLayer::Overlay);
                    parent.setKeyboardInteractivity(LayerShellKeyboard::OnDemand);
                    return [&parent] {
                      parent.setKeyboardInteractivity(LayerShellKeyboard::None);
                      parent.setLayer(LayerShellLayer::Background);
                    };
                  },
          },
      .pointerParentSurface = parent.wlSurface(),
      .inputSerial = event.serial,
      .placement = ContextMenuPopupPlacement{
          .anchor = XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT,
          .gravity = XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT,
      },
  });
}
