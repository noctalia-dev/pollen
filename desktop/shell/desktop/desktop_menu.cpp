#include "shell/desktop/desktop_menu.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/input/key_chord.h"
#include "core/input/key_modifiers.h"
#include "core/log.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "net/url_open.h"
#include "notification/notifications.h"
#include "pollen-desktop-ipc/commands.h"
#include "shell/desktop/desktop_widgets_controller.h"
#include "shell/desktop/icons/desktop_group_panel.h"
#include "shell/desktop/icons/desktop_icons.h"
#include "shell/desktop/icons/desktop_name_dialog.h"
#include "shell/panel/panel_manager.h"
#include "shell/wayland/clipboard_service.h"
#include "shell/wayland/layer_shell.h"
#include "shell/wayland/layer_surface.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"
#include "xdg-shell-client-protocol.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <glib.h>
#include <linux/input-event-codes.h>
#include <thread>
#include <utility>

namespace {
  constexpr Logger kLog("desktop-menu");

  std::optional<std::string> shortcutLabel(const ConfigService& config, KeybindAction action) {
    const auto chords = config.config().keybinds.effective(action);
    if (chords.empty()) {
      return std::nullopt;
    }
    return keyChordDisplayLabel(chords.front());
  }

  LayerShellKeyboard desktopKeyboard(const ConfigService& config) {
    return config.config().desktopIcons.enabled ? LayerShellKeyboard::OnDemand : LayerShellKeyboard::None;
  }

  FileTransferAction pasteAction(const ClipboardFiles& files) {
    return files.cut ? FileTransferAction::Move : FileTransferAction::Copy;
  }

  void trash(std::vector<DesktopFile> files) {
    std::thread([files = std::move(files)] {
      std::string errors;
      for (const auto& file : files) {
        if (const auto error = file.trash()) {
          if (!errors.empty()) {
            errors += '\n';
          }
          errors += file.name + " (" + *error + ")";
        }
      }
      if (!errors.empty()) {
        DeferredCall::callLater([errors = std::move(errors)] {
          notify::error("Pollen Desktop", i18n::tr("desktop-menu.trash-failed"), errors);
        });
      }
    }).detach();
  }

  enum class Action : std::int32_t {
    NewFolder,
    Paste,
    PasteLink,
    Arrange,
    Lock,
    Wallpaper,
    Widgets,
    Icons,
    Displays,
    Settings
  };
} // namespace

DesktopMenu::DesktopMenu(
    WaylandConnection& wayland, RenderContext& renderer, ConfigService& config, PanelManager& panels,
    DesktopWidgetsController& widgets, ClipboardService& clipboard, DesktopIcons& icons
)
    : m_wayland(wayland), m_config(config), m_panels(panels), m_widgets(widgets), m_clipboard(clipboard),
      m_icons(icons), m_menu(wayland, renderer),
      m_nameDialog(std::make_unique<DesktopNameDialog>(wayland, renderer, config)) {
  m_icons.panel().onClosing = [this] { m_menu.close(); };
  m_icons.panel().onMenu = [this](DesktopIconSelection selection, std::uint32_t serial) {
    openIcons(std::move(selection), serial);
  };
  m_config.addReloadCallback(
      [this] {
        if (!m_config.lastChange().desktopIcons) {
          return;
        }
        if (!m_config.config().desktopIcons.enabled) {
          m_menu.close();
          m_nameDialog->destroyPopup();
        }
        for (auto& [output, input] : m_inputs) {
          if (input->keyboardInteractivity() != LayerShellKeyboard::Exclusive) {
            input->setKeyboardInteractivity(desktopKeyboard(m_config));
          }
        }
      },
      "desktop-input"
  );
  m_wayland.extension<FileDrag>().bind(
      &m_clipboard,
      {
          .target = [this](wl_surface* surface, float x, float y, bool internal) -> std::optional<FileDrag::Point> {
            const auto& preferences = m_config.config().desktopIcons;
            if (!preferences.enabled || m_widgets.isEditing() || (internal ? preferences.locked : m_pasting)) {
              return std::nullopt;
            }
            return desktopPoint(surface, x, y);
          },
          .preview = [this](auto point) { m_icons.previewDrag(point); },
          .end = [this](bool dropped) { m_icons.endDrag(dropped); },
          .drop = [this](
                      FileDrag::Drop drop, ClipboardFiles files
                  ) { handleDrop(drop, std::make_shared<ClipboardFiles>(std::move(files))); },
      }
  );
  m_menu.setOnDismissed([this] {
    if (!m_pendingDrop) {
      return;
    }
    // ContextMenuPopup closes before activating an entry. Give the action a chance to take the offer.
    DeferredCall::callLater([this, weak = std::weak_ptr(m_lifetime), pending = m_pendingDrop] {
      if (!weak.expired() && pending == m_pendingDrop) {
        m_pendingDrop.reset();
        m_wayland.extension<FileDrag>().complete(std::nullopt);
      }
    });
  });
}

DesktopMenu::~DesktopMenu() {
  m_icons.panel().onClosing = {};
  m_icons.panel().onMenu = {};
  m_wayland.extension<FileDrag>().bind(nullptr, {});
}

void DesktopMenu::onOutputChange() {
  m_icons.panel().close();
  m_menu.close();
  m_nameDialog->destroyPopup();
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
            .keyboard = desktopKeyboard(m_config),
        }
    );
    input->setConfigureCallback([surface = input.get(), pixel](std::uint32_t, std::uint32_t) {
      auto* wl = surface->wlSurface();
      wl_surface_attach(wl, pixel, 0, 0);
      wl_surface_damage_buffer(wl, 0, 0, 1, 1);
      wl_surface_commit(wl);
    });
    input->setClosedCallback([this] {
      m_menu.close();
      m_nameDialog->destroyPopup();
    });
    if (input->initialize(output.output)) {
      m_inputs.emplace(output.output, std::move(input));
    }
  }
}

std::optional<FileDrag::Point> DesktopMenu::desktopPoint(wl_surface* surface, float x, float y) const {
  if (!surface) {
    return std::nullopt;
  }
  for (const auto& [output, input] : m_inputs) {
    if (input->wlSurface() == surface) {
      return FileDrag::Point{output, x, y};
    }
  }
  return m_icons.dropPoint(surface, x, y);
}

bool DesktopMenu::onKeyboardEvent(const KeyboardEvent& event) {
  if (m_nameDialog->isOpen()) {
    m_nameDialog->onKeyboardEvent(event);
    return true;
  }
  if (m_icons.panel().onKeyboardEvent(event)) {
    return true;
  }
  if (!event.pressed || event.preedit || !m_config.config().desktopIcons.enabled || m_widgets.isEditing()) {
    return false;
  }
  const auto point = desktopPoint(m_wayland.lastKeyboardSurface(), 0, 0);
  if (!point || m_icons.hasPointerPress()) {
    return false;
  }
  const auto matches = [&](KeybindAction action) {
    return m_config.matchesKeybind(action, event.sym, event.modifiers);
  };
  for (const auto action :
       {KeybindAction::Left, KeybindAction::Right, KeybindAction::Up, KeybindAction::Down, KeybindAction::TabNext,
        KeybindAction::TabPrevious, KeybindAction::SelectAll, KeybindAction::Cancel}) {
    if (matches(action)) {
      m_icons.navigate(point->output, action);
      return true;
    }
  }
  if (event.repeat) {
    return false;
  }
  const auto backgroundPosition = [&](PopupAnchorRect fallback) {
    const auto pointer = desktopPoint(
        m_wayland.lastPointerSurface(), static_cast<float>(m_wayland.lastPointerX()),
        static_cast<float>(m_wayland.lastPointerY())
    );
    if (pointer && pointer->output == point->output) {
      return PopupAnchorRect{static_cast<int>(pointer->x), static_cast<int>(pointer->y)};
    }
    return fallback;
  };
  if (matches(KeybindAction::ContextMenu)) {
    if (auto selection = m_icons.keyboardSelection(point->output)) {
      openIcons(std::move(*selection), m_wayland.lastInputSerial());
    } else if (const auto it = m_inputs.find(point->output); it != m_inputs.end()) {
      auto& parent = *it->second;
      const auto anchor =
          backgroundPosition({static_cast<int>(parent.width() / 2), static_cast<int>(parent.height() / 2)});
      openBackground(point->output, parent, m_wayland.lastInputSerial(), anchor);
    }
    return true;
  }
  if (matches(KeybindAction::Paste)) {
    if (const auto files = m_clipboard.clipboardFiles()) {
      const auto target = backgroundPosition({static_cast<int>(point->x), static_cast<int>(point->y)});
      paste(point->output, target.x, target.y, files, pasteAction(*files), false);
    }
    return true;
  }
  for (const auto& [binding, action] : fileShortcuts) {
    if (matches(binding)) {
      if (auto selection = m_icons.keyboardSelection(point->output)) {
        perform(action, std::move(*selection));
      }
      return true;
    }
  }
  return false;
}

void DesktopMenu::resizeIcons(const PointerEvent& event) {
  const float delta = event.axisLines != 0 ? event.axisLines : static_cast<float>(event.axisValue) / 40;
  if (delta * m_iconScroll < 0) {
    m_iconScroll = 0;
  }
  m_iconScroll += delta;
  const float steps = std::trunc(m_iconScroll);
  if (steps == 0) {
    return;
  }
  m_iconScroll -= steps;
  const auto size = m_config.config().desktopIcons.size;
  const auto* const current = std::ranges::find(kDesktopIconSizes, size, &EnumOption<DesktopIconSize>::value);
  const auto index = current - std::begin(kDesktopIconSizes);
  const auto next = std::clamp(index + (steps < 0 ? 1 : -1), std::ptrdiff_t{0}, std::ssize(kDesktopIconSizes) - 1);
  if (next != index && !m_config.setOverride({"desktop_icons", "size"}, std::string{kDesktopIconSizes[next].key})) {
    kLog.warn("could not update desktop icon size");
  }
}

bool DesktopMenu::onPointerEvent(const PointerEvent& event) {
  if (m_nameDialog->onPointerEvent(event)) {
    return true;
  }
  if (m_menu.onPointerEvent(event)) {
    return true;
  }
  // A group has its own full-screen surface. Consume outside presses before routing to either parent.
  const bool pressed = event.type == PointerEvent::Type::Button && event.pressed;
  if (pressed && m_menu.isOpen()) {
    m_menu.close();
    return true;
  }
  if (!m_menu.isOpen() && m_icons.panel().onPointerEvent(event)) {
    return true;
  }
  const bool interactive = !m_menu.isOpen() && !m_nameDialog->isOpen() && !m_widgets.isEditing();
  if (interactive && pressed && event.button == BTN_RIGHT) {
    if (auto selection = m_icons.selectForMenu(event)) {
      openIcons(std::move(*selection), event.serial);
      return true;
    }
  }
  auto* surface = event.surface ? event.surface : m_wayland.lastPointerSurface();
  if (interactive
      && event.type == PointerEvent::Type::Axis
      && event.axis == WL_POINTER_AXIS_VERTICAL_SCROLL
      && m_wayland.keyboardModifiers() == KeyMod::Ctrl
      && m_config.config().desktopIcons.enabled
      && desktopPoint(surface, 0, 0)) {
    if (!m_icons.hasPointerPress()) {
      resizeIcons(event);
    }
    return true;
  }
  for (const auto& [output, input] : m_inputs) {
    if (input->wlSurface() != surface) {
      continue;
    }
    if (m_nameDialog->isOpen()) {
      if (pressed) {
        m_nameDialog->destroyPopup();
      }
      return true;
    }
    if (interactive) {
      m_icons.onBackgroundPointerEvent(output, event);
    }
    if (event.type == PointerEvent::Type::Enter) {
      m_wayland.setCursorShape(event.serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    } else if (interactive && pressed && event.button == BTN_RIGHT) {
      openBackground(output, *input, event.serial, {static_cast<int>(event.sx), static_cast<int>(event.sy)});
    }
    return true;
  }
  return false;
}

void DesktopMenu::handleDrop(FileDrag::Drop drop, std::shared_ptr<const ClipboardFiles> files) {
  auto* const output = drop.point.output;
  const auto x = static_cast<int>(drop.point.x);
  const auto y = static_cast<int>(drop.point.y);
  const auto input = m_inputs.find(output);
  if (input == m_inputs.end() || m_widgets.isEditing() || !m_config.config().desktopIcons.enabled || m_pasting) {
    m_wayland.extension<FileDrag>().complete(std::nullopt);
    return;
  }
  if (drop.shortcut) {
    paste(output, x, y, std::move(files), *drop.shortcut, true);
    return;
  }
  constexpr std::int32_t cancel = -1;
  m_menu.setOnActivate([this, output, x, y](const ContextMenuControlEntry& entry) {
    if (entry.id != cancel && m_pendingDrop) {
      paste(output, x, y, std::exchange(m_pendingDrop, {}), static_cast<FileTransferAction>(entry.id), true);
    }
  });
  show(
      output, *input->second, drop.serial, {x, y},
      {
          {.id = std::to_underlying(FileTransferAction::Link),
           .label = i18n::tr("desktop-menu.link-here"),
           .enabled = drop.canCopy,
           .glyph = "link",
           .shortcut = "Ctrl+Shift"},
          {.id = std::to_underlying(FileTransferAction::Copy),
           .label = i18n::tr("desktop-menu.copy-here"),
           .enabled = drop.canCopy,
           .glyph = "copy",
           .shortcut = "Ctrl"},
          {.id = std::to_underlying(FileTransferAction::Move),
           .label = i18n::tr("desktop-menu.move-here"),
           .enabled = drop.canMove,
           .glyph = "arrows-move",
           .shortcut = "Shift"},
          {.separator = true},
          {.id = cancel,
           .label = i18n::tr("common.actions.cancel"),
           .glyph = "x",
           .shortcut = shortcutLabel(m_config, KeybindAction::Cancel)},
      }
  );
  if (m_menu.isOpen()) {
    m_pendingDrop = std::move(files);
  } else {
    m_wayland.extension<FileDrag>().complete(std::nullopt);
  }
}

void DesktopMenu::paste(
    wl_output* output, int x, int y, std::shared_ptr<const ClipboardFiles> selection, FileTransferAction action,
    bool drop
) {
  if (!selection || m_pasting || !m_config.config().desktopIcons.enabled) {
    if (drop) {
      m_wayland.extension<FileDrag>().complete(std::nullopt);
    }
    return;
  }
  m_pasting = true;
  std::thread([this, weak = std::weak_ptr(m_lifetime), selection = std::move(selection), action, drop, output, x, y] {
    std::vector<std::filesystem::path> created;
    std::vector<std::filesystem::path> remaining;
    std::string errors;
    for (const auto& source : selection->paths) {
      auto result = DesktopFolder::paste(source, action);
      if (result) {
        created.push_back(std::move(*result));
      } else {
        remaining.push_back(source);
        if (!errors.empty()) {
          errors += '\n';
        }
        g_autofree char* name = g_filename_display_basename(source.c_str());
        errors += std::string(name) + " (" + g_strerror(result.error()) + ")";
      }
    }
    DeferredCall::callLater([this, weak, selection, action, drop, output, x, y, created = std::move(created),
                             remaining = std::move(remaining), errors = std::move(errors)] mutable {
      if (weak.expired()) {
        return;
      }
      m_pasting = false;
      if (!created.empty()) {
        m_icons.created(output, x, y, created);
      }
      if (drop) {
        m_wayland.extension<FileDrag>().complete(errors.empty() ? std::optional(action) : std::nullopt);
      } else if (action == FileTransferAction::Move && !created.empty()) {
        m_clipboard.finishCut(selection, std::move(remaining));
      }
      if (!errors.empty()) {
        notify::error("Pollen Desktop", i18n::tr("desktop-menu.paste-failed"), errors);
      }
    });
  }).detach();
}

void DesktopMenu::openBackground(
    wl_output* output, LayerSurface& parent, std::uint32_t serial, PopupAnchorRect anchor
) {
  const auto selection = m_clipboard.clipboardFiles();
  m_menu.setOnActivate([this, output, x = anchor.x, y = anchor.y,
                        selection = std::weak_ptr(selection)](const ContextMenuControlEntry& entry) {
    switch (static_cast<Action>(entry.id)) {
    case Action::NewFolder: {
      const auto input = m_inputs.find(output);
      if (input != m_inputs.end() && m_config.config().desktopIcons.enabled) {
        m_nameDialog->open(
            output, *input->second, std::nullopt,
            [this, output, x, y](const std::filesystem::path& path) { m_icons.created(output, x, y, {&path, 1}); }
        );
      }
      break;
    }
    case Action::Paste:
    case Action::PasteLink:
      if (auto files = selection.lock(); files && files == m_clipboard.clipboardFiles()) {
        const auto operation =
            static_cast<Action>(entry.id) == Action::PasteLink ? FileTransferAction::Link : pasteAction(*files);
        paste(output, x, y, std::move(files), operation, false);
      }
      break;
    case Action::Arrange:
      m_icons.arrangeByName(output);
      break;
    case Action::Lock:
      if (!m_config.setOverride({"desktop_icons", "locked"}, !m_config.config().desktopIcons.locked)) {
        kLog.warn("could not update desktop icon lock");
      }
      break;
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

  std::vector<ContextMenuControlEntry> entries;
  if (m_config.config().desktopIcons.enabled) {
    entries.push_back(
        {.id = std::to_underlying(Action::NewFolder),
         .label = i18n::tr("desktop-menu.new-folder"),
         .glyph = "folder-plus"}
    );
    entries.push_back(
        {.id = std::to_underlying(Action::Paste),
         .label = i18n::tr("clipboard.actions.paste"),
         .enabled = selection && !m_pasting,
         .glyph = "clipboard",
         .shortcut = shortcutLabel(m_config, KeybindAction::Paste)}
    );
    if (selection) {
      entries.push_back(
          {.id = std::to_underlying(Action::PasteLink),
           .label = i18n::tr("desktop-menu.paste-link"),
           .enabled = !m_pasting,
           .glyph = "link"}
      );
    }
    entries.push_back({.separator = true});
    entries.push_back(
        {.id = std::to_underlying(Action::Arrange),
         .label = i18n::tr("desktop-menu.arrange-by-name"),
         .enabled = m_icons.canArrange(output),
         .glyph = "sort-ascending-letters"}
    );
    entries.push_back(
        {.id = std::to_underlying(Action::Lock),
         .label = i18n::tr("desktop-menu.lock-positions"),
         .glyph = m_config.config().desktopIcons.locked ? "check" : ""}
    );
    entries.push_back({.separator = true});
  }
  entries.insert(
      entries.end(),
      {
          {.id = std::to_underlying(Action::Wallpaper), .label = i18n::tr("desktop-menu.wallpaper"), .glyph = "photo"},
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
          {.id = std::to_underlying(Action::Settings), .label = i18n::tr("desktop-menu.settings"), .glyph = "settings"},
      }
  );
  show(output, parent, serial, anchor, std::move(entries));
}

void DesktopMenu::openIcons(DesktopIconSelection selection, std::uint32_t serial) {
  const auto it = m_inputs.find(selection.output);
  if (it == m_inputs.end()) {
    return;
  }
  const auto item = [this](FileAction action, std::string label, std::string glyph) {
    ContextMenuControlEntry entry{
        .id = std::to_underlying(action), .label = std::move(label), .glyph = std::move(glyph)
    };
    for (const auto& [binding, candidate] : fileShortcuts) {
      if (candidate == action) {
        entry.shortcut = shortcutLabel(m_config, binding);
        break;
      }
    }
    return entry;
  };
  if (!selection.group && selection.files.empty()) {
    return;
  }
  std::vector<ContextMenuControlEntry> entries{item(FileAction::Open, i18n::tr("desktop-menu.open"), "external-link")};
  if (selection.group) {
    entries.push_back(item(FileAction::Rename, i18n::tr("desktop-menu.rename"), "pencil"));
    entries.back().enabled = !m_config.config().desktopIcons.locked;
    entries.push_back(item(FileAction::Ungroup, i18n::tr("desktop-menu.ungroup"), "layout-grid"));
    entries.back().enabled = !m_config.config().desktopIcons.locked;
  } else {
    entries.insert(
        entries.end(),
        {item(FileAction::Reveal, i18n::tr("desktop-menu.reveal"), "folder-open"),
         {.separator = true},
         item(FileAction::Cut, i18n::tr("clipboard.actions.cut"), "cut"),
         item(FileAction::Copy, i18n::tr("clipboard.actions.copy"), "copy"),
         {.separator = true}}
    );
    if (selection.files.size() == 1) {
      entries.push_back(item(FileAction::Rename, i18n::tr("desktop-menu.rename"), "pencil"));
      entries.back().enabled = selection.files.front().canRename;
    }
    const bool shortcuts =
        std::ranges::all_of(selection.files, [](const auto& file) { return file.symlink || file.isAppShortcut(); });
    entries.push_back(item(
        FileAction::Trash, i18n::tr(shortcuts ? "desktop-menu.remove-from-desktop" : "desktop-menu.trash"), "trash"
    ));
    entries.back().destructive = true;
    entries.push_back({.separator = true});
    entries.push_back(item(FileAction::Properties, i18n::tr("desktop-menu.properties"), "info-circle"));
  }
  auto* const output = selection.output;
  const auto anchor = selection.menuAnchor;
  m_menu.setOnActivate([this, selection = std::move(selection)](const ContextMenuControlEntry& entry) mutable {
    m_icons.panel().close();
    perform(static_cast<FileAction>(entry.id), std::move(selection));
  });
  auto* panel = m_icons.panel().surface();
  show(output, panel ? *panel : *it->second, serial, anchor, std::move(entries));
}

void DesktopMenu::perform(FileAction action, DesktopIconSelection selection) {
  auto* const output = selection.output;
  const auto parent = m_inputs.find(output);
  if (parent == m_inputs.end()) {
    return;
  }
  if (selection.group) {
    if (action == FileAction::Open) {
      m_icons.panel().open(std::move(selection));
    } else if (action == FileAction::Ungroup) {
      m_icons.ungroup(selection);
    } else if (action == FileAction::Rename && !m_config.config().desktopIcons.locked) {
      m_icons.panel().open(std::move(selection), DesktopGroupPanel::Mode::Rename);
    }
    return;
  }
  if (selection.files.empty()) {
    return;
  }
  auto& files = selection.files;
  switch (action) {
  case FileAction::Ungroup:
    break;
  case FileAction::Open:
    m_icons.open(output, std::move(files));
    break;
  case FileAction::Rename: {
    if (files.size() != 1 || !files.front().canRename) {
      return;
    }
    const auto from = files.front().path;
    m_nameDialog->open(
        output, *parent->second, std::move(files.front()),
        [this, from, cell = selection.anchor](const std::filesystem::path& to) { m_icons.renamed(from, to, cell); }
    );
    break;
  }
  case FileAction::Trash:
    trash(std::move(files));
    break;
  case FileAction::Cut:
  case FileAction::Copy:
  case FileAction::Properties:
  case FileAction::Reveal: {
    std::vector<std::filesystem::path> paths;
    paths.reserve(files.size());
    for (const auto& file : files) {
      paths.push_back(file.path);
    }
    if (action == FileAction::Cut || action == FileAction::Copy) {
      if (!m_clipboard.copyFiles({std::move(paths), action == FileAction::Cut})) {
        notify::error("Pollen Desktop", i18n::tr("desktop-menu.clipboard-failed"), "");
      }
      break;
    }
    const auto token = m_wayland.requestActivationToken(parent->second->wlSurface());
    const auto operation =
        action == FileAction::Properties ? net::FileManagerAction::Properties : net::FileManagerAction::Reveal;
    const auto failed = [] {
      notify::error("Pollen Desktop", i18n::tr("desktop-menu.open-failed"), i18n::tr("desktop-menu.manager-failed"));
    };
    if (!net::fileManager(operation, paths, token, failed)) {
      failed();
    }
    break;
  }
  }
}

void DesktopMenu::show(
    wl_output* output, LayerSurface& parent, std::uint32_t serial, PopupAnchorRect anchor,
    std::vector<ContextMenuControlEntry> entries
) {
  // Raise only the transparent input surface so either menu can extend above windows.
  m_menu.open({
      .entries = std::move(entries),
      .maxMenuWidth = Style::menuAutoMaxWidth,
      .anchor = anchor,
      .parent =
          {
              .attach = LayerShell::popupAttach(parent.layerSurface()),
              .output = output,
              .keyboardGrab = [this, &parent] -> std::function<void()> {
                if (&parent == m_icons.panel().surface()) {
                  return {};
                }
                parent.setLayer(LayerShellLayer::Overlay);
                parent.setKeyboardInteractivity(LayerShellKeyboard::OnDemand);
                return [this, &parent] {
                  parent.setKeyboardInteractivity(desktopKeyboard(m_config));
                  parent.setLayer(LayerShellLayer::Background);
                };
              },
          },
      .pointerParentSurface = parent.wlSurface(),
      .inputSerial = serial,
      .placement = ContextMenuPopupPlacement{
          .anchor = XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT,
          .gravity = XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT,
      },
  });
}
