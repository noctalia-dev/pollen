#include "app/tab_commands.h"

#include "app/browser_window.h"
#include "app/file_chooser_session.h"
#include "app/page/browser_page.h"
#include "config/settings.h"
#include "core/deferred_call.h"
#include "i18n/i18n.h"
#include "ui/controls/context_menu.h"

#include <array>
#include <cstddef>
#include <utility>
#include <vector>

void TabCommands::defer(
    luciole::WindowId window, luciole::TabId tab, WorkspaceCommand command, std::optional<luciole::Location> location
) {
  if (m_host.window(window).chooser()) {
    return;
  }
  if ((command == WorkspaceCommand::CopyOther || command == WorkspaceCommand::MoveOther) && !location) {
    if (auto other = m_model.other(window)) {
      location = m_host.page(*other).location();
    }
  }
  const std::weak_ptr<int> lifetime = m_lifetime;
  DeferredCall::callLater([this, lifetime, window, tab, command, location = std::move(location)] {
    if (!lifetime.expired() && m_model.owner(tab) == window) {
      execute(window, tab, command, location);
    }
  });
}

void TabCommands::execute(
    luciole::WindowId window, luciole::TabId tab, WorkspaceCommand command,
    const std::optional<luciole::Location>& destination
) {
  auto& host = m_host.window(window);
  auto& page = m_host.page(tab);
  const auto limitError = [&] {
    page.workspaceError(m_host.freePages() == 0 ? i18n::tr("app.limit.pages") : i18n::tr("app.limit.tabs"));
  };
  switch (command) {
  case WorkspaceCommand::ClosePane:
    m_model.closePane(window, tab);
    break;
  case WorkspaceCommand::NewTab:
  case WorkspaceCommand::OpenTab:
  case WorkspaceCommand::NewBackgroundTab: {
    const bool activate =
        command == WorkspaceCommand::NewTab || (command == WorkspaceCommand::OpenTab && page.options().switchToNewTab);
    if (!m_host.newTab(window, destination ? destination : page.location(), PageSource::Folder, tab, activate)) {
      limitError();
    }
    break;
  }
  case WorkspaceCommand::Duplicate: {
    const auto source = m_model.layout(tab);
    if (source.secondary && m_host.freePages() < 2) {
      page.workspaceError(i18n::tr("app.limit.pages"));
      break;
    }
    const auto clone =
        m_host.newTab(window, m_host.page(source.primary).location(), PageSource::Duplicate, source.primary);
    if (!clone) {
      limitError();
    } else if (source.secondary) {
      const auto secondary = m_model.addPane(window);
      m_host.createPage(
          window, secondary, m_host.page(source.secondary).location(), source.secondary, PageSource::Duplicate
      );
      m_model.resize(window, source.fraction);
      if (source.active == source.primary) {
        m_model.focus(window, clone);
      }
    }
    break;
  }
  case WorkspaceCommand::Close:
    m_model.close(tab);
    break;
  case WorkspaceCommand::Reopen:
    if (m_model.reopen(window, tab)) {
      for (auto id : m_model.layout(m_model.windows().at(window).active).pages()) {
        m_host.page(id).rebind(host.surface(), host.dispatcher());
      }
    } else if (!m_model.closed().empty()) {
      page.workspaceError(i18n::tr("app.limit.tabs"));
    }
    break;
  case WorkspaceCommand::NewWindow: {
    if (m_host.freePages() == 0) {
      page.workspaceError(i18n::tr("app.limit.pages"));
      break;
    }
    // Single-window mode turns an explicit new window into a tab of the current one.
    if (m_settings.singleWindow) {
      if (!m_host.newTab(window, destination ? destination : page.location())) {
        page.workspaceError(i18n::tr("app.limit.tabs"));
      }
      break;
    }
    if (auto id = m_host.newWindow()) {
      const bool restored = !destination && m_host.restoreLastWindow(id);
      if (!restored && !m_host.newTab(id, destination ? destination : page.location())) {
        m_host.window(id).surface().close();
        page.workspaceError(i18n::tr("app.limit.tabs-window"));
      }
    } else {
      page.workspaceError(i18n::tr("app.limit.tabs-window"));
    }
    break;
  }
  case WorkspaceCommand::CloseWindow:
    host.surface().close();
    return;
  case WorkspaceCommand::Detach:
  case WorkspaceCommand::MoveWindow: {
    luciole::WindowId destinationWindow = 0;
    if (command == WorkspaceCommand::Detach) {
      destinationWindow = m_settings.singleWindow ? luciole::WindowId{0} : m_host.newWindow(true);
    } else {
      destinationWindow = m_host.nextBrowsingWindow(window);
    }
    if (destinationWindow) {
      const auto pages = m_model.layout(tab).pages();
      for (auto id : pages) {
        host.releasePage(id);
      }
      if (m_model.move(tab, destinationWindow, m_model.windows().at(destinationWindow).activePane().tabs.size())) {
        auto& target = m_host.window(destinationWindow);
        for (auto id : pages) {
          m_host.page(id).rebind(target.surface(), target.dispatcher());
        }
        target.surface().requestLayout();
      }
    }
    break;
  }
  case WorkspaceCommand::Split:
    m_model.select(window, tab);
    if (m_model.other(window)) {
      m_model.unsplit(window);
    } else if (!m_host.newPane(window, page.location(), PageSource::Duplicate)) {
      limitError();
    }
    break;
  case WorkspaceCommand::SwitchArea:
    if (auto other = m_model.other(window)) {
      m_model.focus(window, *other);
    }
    break;
  case WorkspaceCommand::Swap:
    m_model.swapPanes(tab);
    break;
  case WorkspaceCommand::OpenOther:
    if (auto other = m_model.other(window)) {
      if (destination) {
        m_host.page(*other).open(*destination);
      }
    } else if (!m_host.newPane(window, destination ? destination : page.location())) {
      limitError();
    }
    break;
  case WorkspaceCommand::CopyOther:
  case WorkspaceCommand::MoveOther:
    if (destination) {
      page.transferTo(*destination, command == WorkspaceCommand::CopyOther);
    }
    break;
  }
  host.surface().requestLayout();
  if (!m_model.windows().at(window).active) {
    host.surface().close();
  }
}

void TabCommands::showTabMenu(luciole::WindowId window, luciole::TabId tab, float x, float y) {
  auto& page = m_host.page(m_model.windows().at(window).active);
  std::vector<ContextMenuControlEntry> entries{
      {.id = 0,
       .label = i18n::tr("app.tab-menu.new"),
       .glyph = "plus",
       .shortcut = luciole::keybindShortcutOptionalLabel(luciole::KeybindCommand::NewTab)},
      {.id = 1,
       .label = i18n::tr("app.tab-menu.duplicate"),
       .glyph = "copy",
       .shortcut = luciole::keybindShortcutOptionalLabel(luciole::KeybindCommand::DuplicateTab)},
      {.id = 2,
       .label = i18n::tr("app.tab-menu.close"),
       .glyph = "x",
       .shortcut = luciole::keybindShortcutOptionalLabel(luciole::KeybindCommand::CloseTab)},
      {.id = 3,
       .label = i18n::tr("app.tab-menu.reopen-closed"),
       .glyph = "history",
       .shortcut = luciole::keybindShortcutOptionalLabel(luciole::KeybindCommand::ReopenTab)},
      {.label = "", .separator = true},
      {.id = 4,
       .label = i18n::tr("app.tab-menu.split-view"),
       .glyph = "columns",
       .shortcut = luciole::keybindShortcutOptionalLabel(luciole::KeybindCommand::SplitView)},
      {.id = 5, .label = i18n::tr("app.tab-menu.swap-panes"), .glyph = "arrows-cross"}
  };
  if (!m_settings.singleWindow) {
    entries.push_back({.id = 6, .label = i18n::tr("app.tab-menu.move-new-window"), .glyph = "device-desktop"});
    entries.push_back({.id = 7, .label = i18n::tr("app.tab-menu.move-next-window"), .glyph = "arrow-right"});
  }
  page.workspaceMenu(
      std::move(entries),
      [this, window, tab](int id) {
        const std::array commands{WorkspaceCommand::NewTab, WorkspaceCommand::Duplicate, WorkspaceCommand::Close,
                                  WorkspaceCommand::Reopen, WorkspaceCommand::Split,     WorkspaceCommand::Swap,
                                  WorkspaceCommand::Detach, WorkspaceCommand::MoveWindow};
        if (id >= 0 && static_cast<std::size_t>(id) < commands.size()) {
          defer(window, m_model.layout(tab).active, commands[static_cast<std::size_t>(id)]);
        }
      },
      x, y
  );
}
