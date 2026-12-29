#include "shell/bar/widgets/dock/actions.h"

#include "config/config_service.h"
#include "config/output_config_resolve.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "render/scene/input_area.h"
#include "shell/bar/widget.h"
#include "shell/bar/widget_scope.h"
#include "shell/bar/widgets/dock/model.h"
#include "shell/wayland/layer_shell.h"
#include "shell/wayland/layer_surface.h"
#include "system/desktop_entry_launch.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/style.h"
#include "umbriel/desktop_state.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"
#include "xdg-shell-client-protocol.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

namespace shell::dock {
  namespace {
    constexpr Logger kLog("dock");
    using pollen::desktop::ipc::dock::kPinned;

    bool pinsUnchanged(const WidgetConfig& widget, const std::vector<std::string>& original) {
      if (widget.type != "dock") {
        return false;
      }
      const auto* setting = widget.findSetting(kPinned);
      if (!setting) {
        return original.empty();
      }
      if (const auto* ids = std::get_if<std::vector<std::string>>(setting)) {
        return *ids == original;
      }
      const auto* id = std::get_if<std::string>(setting);
      return id && original.size() == 1 && original.front() == *id;
    }

    ContextMenuPopupPlacement placement(std::uint32_t anchors) {
      constexpr auto gap = static_cast<std::int32_t>(Style::spaceMd);
      if (!(anchors & LayerShellAnchor::Top)) {
        return {XDG_POSITIONER_ANCHOR_TOP, XDG_POSITIONER_GRAVITY_TOP, 0, -gap};
      }
      if (!(anchors & LayerShellAnchor::Left)) {
        return {XDG_POSITIONER_ANCHOR_LEFT, XDG_POSITIONER_GRAVITY_LEFT, -gap, 0};
      }
      if (!(anchors & LayerShellAnchor::Right)) {
        return {XDG_POSITIONER_ANCHOR_RIGHT, XDG_POSITIONER_GRAVITY_RIGHT, gap, 0};
      }
      return {XDG_POSITIONER_ANCHOR_BOTTOM, XDG_POSITIONER_GRAVITY_BOTTOM, 0, gap};
    }
  } // namespace

  Actions::Actions(
      umbriel::DesktopState& platform, WaylandConnection& wayland, ConfigService& config, const DockModel& model,
      const DockWidgetOptions& options, const Widget& widget, wl_output* host
  )
      : m_platform(platform), m_wayland(wayland), m_config(config), m_model(model), m_options(options),
        m_widget(widget), m_host(host) {}

  Actions::~Actions() {
    if (m_popup) {
      m_popup->setOnDismissed({});
    }
  }

  void Actions::activate(std::size_t index, bool primary) {
    const auto& tile = m_model.tiles[index];
    if (const auto* target = m_model.target(tile, primary)) {
      const auto op = primary && tile.members.size() == 1 ? WindowAction::Toggle : WindowAction::Focus;
      act(tile, op, static_cast<std::size_t>(target - m_model.windows.data()));
    } else if (primary && tile.favorite && tile.entry) {
      launch(index);
    }
  }

  void Actions::close(std::size_t index) {
    const auto& tile = m_model.tiles[index];
    if (const auto* target = m_model.target(tile, false)) {
      act(tile, WindowAction::Close, static_cast<std::size_t>(target - m_model.windows.data()));
    }
  }

  void Actions::actOnMember(std::size_t tile, std::size_t member, WindowAction action) {
    const auto& current = m_model.tiles[tile];
    act(current, action, current.members[member]);
  }

  void Actions::act(const Tile& tile, WindowAction action, std::optional<std::size_t> member) {
    if (!m_wayland.outputs().find(m_host)) {
      return;
    }
    // A compositor event may have arrived since the bar's last deferred refresh. Never substitute another window.
    const auto indices = member ? std::span<const std::size_t>(&*member, 1) : std::span(tile.members);
    const bool checkWorkspace =
        m_options.grouped() || m_options.onlyActiveWorkspace || !m_options.hiddenWorkspaces.empty();
    wl_output* output = nullptr;
    std::vector<umbriel::Window> live;
    std::vector<Workspace> workspaces;
    for (const auto index : indices) {
      if (output != m_model.windowOutputs[index]) {
        output = m_model.windowOutputs[index];
        live = m_platform.windows(output);
        if (checkWorkspace) {
          workspaces = m_platform.workspaces(output);
        }
      }
      const auto& expected = m_model.windows[index];
      const auto it = std::ranges::find(live, expected.windowId, &umbriel::Window::windowId);
      if (it == live.end() || it->workspaceId != expected.workspaceId || it->appId != expected.appId) {
        return;
      }
      if (checkWorkspace) {
        const auto ws = std::ranges::find(workspaces, it->workspaceId, &Workspace::id);
        if (ws == workspaces.end() || !includesWorkspace(*ws, m_options)) {
          return;
        }
      }
      if (action == WindowAction::Minimize
          && (!it->minimizeState || !it->minimizeState->minimizable || it->minimizeState->minimized)) {
        return;
      }
    }
    // Validate the whole set before closing the first member of a group.
    for (const auto index : indices) {
      const auto& windowId = m_model.windows[index].windowId;
      switch (action) {
      case WindowAction::Focus:
        m_platform.focusWindow(windowId);
        break;
      case WindowAction::Toggle:
        m_platform.focusOrMinimizeWindow(windowId);
        break;
      case WindowAction::Minimize:
        m_platform.minimizeWindow(windowId);
        break;
      case WindowAction::Close:
        m_platform.closeWindow(windowId);
        break;
      }
    }
  }

  void Actions::launch(std::size_t index, std::string action) {
    // Getting a token can dispatch Wayland events. Resolve the entry again after the roundtrip.
    DeferredCall::callLater([this, weak = std::weak_ptr(m_lifetime), index, key = m_model.tiles[index].key,
                             generation = m_model.generation, action = std::move(action)] {
      const auto current = [&] {
        return !weak.expired()
            && m_model.generation == generation
            && m_model.tiles[index].key == key
            && m_wayland.outputs().find(m_host);
      };
      if (!current()) {
        return;
      }
      std::string token;
      if (m_wayland.hasXdgActivation()) {
        token = m_wayland.requestActivationToken(nullptr);
      }
      if (!current()) {
        return;
      }
      const auto& entry = *m_model.tiles[index].entry;
      const auto& shell = m_config.config().shell;
      desktop_entry_launch::LaunchOptions options{
          .activationToken = std::move(token),
          .runAsSystemdService = shell.launchAppsAsSystemdServices,
          .customCommand = shell.launchAppsCustomCommand,
          .dbusActivatable = entry.dbusActivatable,
          .dbusAppId = entry.id,
      };
      if (action.empty()) {
        if (!desktop_entry_launch::launchEntry(entry, options)) {
          kLog.warn("Could not launch {}", entry.id);
        }
      } else {
        const auto it = std::ranges::find(entry.actions, action, &DesktopAction::id);
        if (it != entry.actions.end()
            && !desktop_entry_launch::launchAction(*it, entry.id, entry.workingDir, entry.terminal, options)) {
          kLog.warn("Could not launch action {} for {}", action, entry.id);
        }
      }
    });
  }

  bool Actions::reorder(std::size_t from, std::size_t to) {
    if (from == to || from >= m_model.favorites || to >= m_model.favorites || m_widget.configName().empty()) {
      return false;
    }
    auto pins = normalizedPins(m_options.pinned);
    const auto source = pins.begin() + static_cast<std::ptrdiff_t>(from);
    const auto destination = pins.begin() + static_cast<std::ptrdiff_t>(to);
    if (from < to) {
      std::rotate(source, source + 1, destination + 1);
    } else {
      std::rotate(destination, source, source + 1);
    }
    writePins(std::move(pins), true);
    return true;
  }

  void Actions::togglePin(const Tile& tile) {
    auto pins = normalizedPins(m_options.pinned);
    if (std::erase(pins, tile.appId) == 0) {
      pins.push_back(tile.appId);
    }
    writePins(std::move(pins), false);
  }

  void Actions::writePins(std::vector<std::string> pins, bool reordered) {
    // The write can rebuild every bar sharing this widget, including the caller's input area.
    DeferredCall::callLater([this, weak = std::weak_ptr(m_lifetime), name = std::string(m_widget.configName()),
                             original = m_options.pinned, generation = m_model.generation, pins = std::move(pins),
                             reordered] mutable {
      if (weak.expired()) {
        return;
      }
      const auto& cfg = m_config.config();
      const auto base = std::ranges::find(cfg.bars, m_widget.actionContext().barName, &BarConfig::name);
      const auto* output = m_wayland.outputs().find(m_host);
      if (m_model.generation == generation && m_widget.configName() == name && output && base != cfg.bars.end()) {
        const auto bar = pollen::desktop::config::resolveForOutput(*base, cfg.shell, *output);
        if (pinsUnchanged(pollen::desktop::config::resolveBarWidget(cfg, bar, name), original)) {
          auto& config = m_config;
          if (config.setOverride(pollen::desktop::bar::widgetSettingPath(bar, name, kPinned), std::move(pins))) {
            return;
          }
          kLog.warn("Could not update widget.{}.{}: {}", name, kPinned, config.lastMutationError());
        }
      }
      if (reordered && !weak.expired() && onReorderFailed) {
        onReorderFailed();
      }
    });
  }

  bool Actions::open() const { return m_popup && m_popup->isOpen(); }

  void Actions::dismiss() {
    if (open()) {
      m_popup->close();
    }
  }

  bool Actions::onPointerEvent(const PointerEvent& event) {
    if (!open()) {
      return false;
    }
    if (m_popup->onPointerEvent(event)) {
      return true;
    }
    if (event.type == PointerEvent::Type::Button && event.pressed) {
      dismiss();
      return true;
    }
    return false;
  }

  void Actions::menu(std::size_t tile, InputArea& area) { show(area, tile); }

  void Actions::overflowMenu(InputArea& area) { show(area, std::nullopt); }

  void Actions::show(InputArea& area, std::optional<std::size_t> tile) {
    auto* surface = m_wayland.lastPointerSurface();
    const auto* parent = m_wayland.extension<LayerShell>().layerSurfaceOwnerFor(surface);
    if (open() || !parent || !parent->renderContext() || !parent->layerSurface() || !m_wayland.outputs().find(m_host)) {
      return;
    }
    if (!m_popup) {
      m_popup = std::make_unique<ContextMenuPopup>(m_wayland, *parent->renderContext());
    }
    m_menuTile = tile;
    m_menuGeneration = m_model.generation;
    auto rows = entries();
    if (rows.empty()) {
      return;
    }
    float x = 0, y = 0;
    Node::absolutePosition(&area, x, y);
    const auto anchor = InputRect::fromLayout({x, y, area.width(), area.height()});
    const auto weak = std::weak_ptr(m_lifetime);
    m_popup->setOnDismissed({});
    m_popup->open({
        .entries = std::move(rows),
        .minMenuWidth = 240.0F,
        .maxMenuWidth = Style::menuAutoMaxWidth,
        .maxVisible = 12,
        .anchor = {anchor.x, anchor.y, anchor.width, anchor.height},
        .parent =
            {.attach = LayerShell::popupAttach(parent->layerSurface()),
             .output = m_host,
             .keyboardGrab = m_wayland.extension<LayerShell>().popupKeyboardGrab(surface)},
        .pointerParentSurface = surface,
        .placement = placement(parent->anchor()),
    });
    if (weak.expired() || !open()) {
      return;
    }
    m_popup->setOnDismissed([this] {
      m_popup->setOnActivate({});
      if (onDismiss) {
        onDismiss();
      }
    });
    if (onOpen) {
      onOpen();
    }
  }

  void Actions::refresh() {
    if (!open()) {
      return;
    }
    if (m_model.generation != m_menuGeneration || !m_wayland.outputs().find(m_host)) {
      dismiss();
    } else if (m_model.revision != m_menuRevision) {
      m_popup->setEntries(entries());
    }
  }

  std::vector<ContextMenuControlEntry> Actions::entries() {
    m_menuRevision = m_model.revision;
    std::vector<ContextMenuControlEntry> rows;
    // A click may be delivered from the previous frame after a refresh. Never reuse its row ID.
    const auto base = m_nextId;
    auto commands = std::make_shared<std::vector<std::function<void()>>>();
    auto add = [&](std::string label, std::function<void()> command,
                   std::uint8_t depth = 0) -> ContextMenuControlEntry& {
      commands->push_back(std::move(command));
      return rows.emplace_back(
          ContextMenuControlEntry{
              .id = static_cast<std::int32_t>(m_nextId++), .label = std::move(label), .indentLevel = depth
          }
      );
    };
    auto separator = [&] {
      if (!rows.empty()) {
        rows.push_back({.enabled = false, .separator = true});
      }
    };
    auto append = [&](std::size_t index) {
      const auto& tile = m_model.tiles[index];
      const std::uint8_t level = m_menuTile ? 0 : 1;
      if (!m_menuTile) {
        const auto& title = m_model.title(tile);
        auto& primary =
            add(title.empty() && !tile.members.empty() ? m_model.windows[tile.members.front()].windowId : title,
                [this, index] { activate(index); });
        primary.enabled = !tile.members.empty() || tile.entry.has_value();
        primary.glyph = tile.favorite ? "pin-filled" : "app-window";
      } else if (tile.members.empty() && tile.entry) {
        add(i18n::tr("launcher.context-menu.open"), [this, index] { activate(index); });
      }
      const bool pinned = tile.favorite || (!tile.appId.empty() && std::ranges::contains(m_options.pinned, tile.appId));
      if (!m_widget.configName().empty() && (pinned || (tile.entry && !tile.entry->id.empty()))) {
        add(
            i18n::tr(pinned ? "launcher.context-menu.unpin-from-dock" : "launcher.context-menu.pin-to-dock"),
            [this, index] { togglePin(m_model.tiles[index]); }, level
        );
      }
      if (tile.entry) {
        for (const auto& action : tile.entry->actions) {
          add(action.name, [this, index, id = action.id] { launch(index, id); }, level);
        }
      }
      if (m_menuTile && !tile.members.empty()) {
        separator();
      }
      for (std::size_t i = 0; i < tile.members.size(); ++i) {
        const auto& window = m_model.windows[tile.members[i]];
        const auto run = [this, index, i](WindowAction operation) { actOnMember(index, i, operation); };
        const auto state = window.minimizeState;
        auto label = window.title.empty() ? tile.appId : window.title;
        if (label.empty()) {
          label = window.windowId;
        }
        if (state && state->minimized) {
          label += " (" + i18n::tr("common.minimized") + ")";
        }
        auto& focus = add(std::move(label), [run] { run(WindowAction::Focus); }, level);
        if (window.windowId == m_model.focused) {
          focus.glyph = "check";
        }
        if (state && (state->minimized || state->minimizable)) {
          add(
              i18n::tr(state->minimized ? "common.restore" : "common.minimize"),
              [run, restore = state->minimized] { run(restore ? WindowAction::Focus : WindowAction::Minimize); },
              level + 1
          );
        }
        add(i18n::tr("dock.actions.close"), [run] { run(WindowAction::Close); }, level + 1).destructive = true;
      }
      if (tile.members.size() > 1) {
        add(
            i18n::tr("dock.actions.close-all"),
            [this, index] { act(m_model.tiles[index], WindowAction::Close, std::nullopt); }, level
        )
            .destructive = true;
      }
    };
    if (m_menuTile) {
      append(*m_menuTile);
    } else {
      const auto end = m_model.groups.empty() ? m_model.tiles.size() : m_model.favorites;
      for (std::size_t i = 0; i < end; ++i) {
        separator();
        append(i);
      }
      for (const auto& group : m_model.groups) {
        if (!group.visible) {
          continue;
        }
        separator();
        add(
            group.label.empty() ? group.workspace.id : group.label,
            [this, output = group.output, workspace = group.workspace] {
              if (m_wayland.outputs().find(output)) {
                m_platform.activateWorkspace(output, workspace);
              }
            }
        ).glyph = "apps";
        for (auto index = group.first; index < group.end; ++index) {
          append(index);
        }
      }
    }
    m_popup->setOnActivate([this, weak = std::weak_ptr(m_lifetime), generation = m_menuGeneration, tile = m_menuTile,
                            key = m_menuTile ? m_model.tiles[*m_menuTile].key : std::string{}, base,
                            commands = std::move(commands)](const ContextMenuControlEntry& row) {
      const auto command = static_cast<std::uint32_t>(row.id) - base;
      if (!weak.expired()
          && generation == m_model.generation
          && (!tile || m_model.tiles[*tile].key == key)
          && m_wayland.outputs().find(m_host)
          && command < commands->size()) {
        (*commands)[command]();
      }
    });
    return rows;
  }
} // namespace shell::dock
