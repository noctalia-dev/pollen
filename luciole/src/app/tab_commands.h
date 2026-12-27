#pragma once

#include "app/workspace_command.h"
#include "browser/tab_workspace.h"
#include "fs/location.h"

#include <cstddef>
#include <memory>
#include <optional>

namespace luciole {
  struct BrowserSettings;
}
class BrowserPage;
class BrowserWindow;

// How a new page opens its folder: like any navigation, as a location given at launch, or as a copy of the page it
// comes from.
enum class PageSource { Folder, Launch, Duplicate };

// The pages and windows the commands work on, which the application owns.
class TabCommandHost {
public:
  virtual BrowserPage& page(luciole::TabId tab) = 0;
  virtual BrowserWindow& window(luciole::WindowId id) = 0;
  // How many more pages may be opened.
  virtual std::size_t freePages() const = 0;
  // These return 0 when the tab or page limit is reached.
  virtual luciole::TabId newTab(
      luciole::WindowId window, std::optional<luciole::Location> location, PageSource source = PageSource::Folder,
      luciole::TabId origin = 0, bool activate = true
  ) = 0;
  virtual luciole::TabId newPane(
      luciole::WindowId window, std::optional<luciole::Location> location, PageSource source = PageSource::Folder
  ) = 0;
  // `detached`: for a tab that already owns its page, so the limits do not apply.
  virtual luciole::WindowId newWindow(bool detached = false) = 0;
  // Creates the page of tab `id`, which the workspace already holds. `previous` gives it its view options.
  virtual luciole::TabId createPage(
      luciole::WindowId window, luciole::TabId id, std::optional<luciole::Location> location, luciole::TabId previous,
      PageSource source
  ) = 0;
  virtual bool restoreLastWindow(luciole::WindowId window) = 0;
  // The browser window after `window`, starting over at the first; 0 when there is no other.
  virtual luciole::WindowId nextBrowsingWindow(luciole::WindowId window) const = 0;

protected:
  ~TabCommandHost() = default;
};

// Carries out the window, tab and pane commands of keys, menus, pages and tab strips. Owns the commands still waiting
// for the main loop.
class TabCommands {
public:
  TabCommands(TabCommandHost& host, luciole::TabWorkspace& model, const luciole::BrowserSettings& settings)
      : m_host(host), m_model(model), m_settings(settings) {}
  TabCommands(const TabCommands&) = delete;
  TabCommands& operator=(const TabCommands&) = delete;

  // Runs `command` for `tab` on the next main loop iteration, as it may destroy the caller. A FileChooser window has
  // no commands.
  void defer(
      luciole::WindowId window, luciole::TabId tab, WorkspaceCommand command,
      std::optional<luciole::Location> location = std::nullopt
  );
  void showTabMenu(luciole::WindowId window, luciole::TabId tab, float x, float y);

private:
  void execute(
      luciole::WindowId window, luciole::TabId tab, WorkspaceCommand command,
      const std::optional<luciole::Location>& destination
  );

  TabCommandHost& m_host;
  luciole::TabWorkspace& m_model;
  const luciole::BrowserSettings& m_settings;
  // Drops waiting commands with the application.
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};
