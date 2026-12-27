#pragma once

#include "app/pane_dividers.h"
#include "app/tab_strip.h"
#include "browser/tab_workspace.h"
#include "clipboard/text_clipboard.h"
#include "platform/desktop_integration.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/node.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace luciole {
  struct Bookmark;
}
class AnimationManager;
class BrowserPage;
class FileChooserSession;
class InputArea;
class RenderContext;
class TabCommands;
class TextInputService;
class TooltipPresenter;
class WaylandConnection;
struct KeyboardEvent;

// What a window asks of the application, which owns the pages.
class BrowserWindowHost : public TabStripHost {
public:
  virtual BrowserPage& page(luciole::TabId tab) = 0;
  // The page on `surface` whose menu or dialog is open; null when there is none. It need not be mounted.
  virtual BrowserPage* popupOn(const luciole::WindowSurface& surface) = 0;
  // The compositor configured the window on `surface`.
  virtual void windowConfigured(const luciole::WindowSurface& surface) = 0;
  // A frame of any window reached the screen.
  virtual void windowPresented() = 0;

protected:
  ~BrowserWindowHost() = default;
};

// One browser or FileChooser window: its surface, input and scene, and the pages mounted in it. Lays out the chrome
// around the panes and routes the window's input between the tab strip, the dividers and the pages.
class BrowserWindow {
public:
  // `chooser` makes it a FileChooser window: one tab, no workspace commands, never saved. Throws when the surface
  // cannot be created.
  BrowserWindow(
      luciole::WindowId id, WaylandConnection& connection, RenderContext& renderer, AnimationManager& animations,
      TextInputService& input, BrowserWindowHost& host, TabCommands& commands, luciole::TabWorkspace& model,
      const luciole::BrowserSettings& settings, std::unique_ptr<FileChooserSession> chooser
  );
  ~BrowserWindow();
  BrowserWindow(const BrowserWindow&) = delete;
  BrowserWindow& operator=(const BrowserWindow&) = delete;

  luciole::WindowId id() const { return m_id; }
  luciole::WindowSurface& surface() { return m_surface; }
  const luciole::WindowSurface& surface() const { return m_surface; }
  InputDispatcher& dispatcher() { return m_dispatcher; }
  // Null in a browser window.
  FileChooserSession* chooser() const { return m_chooser.get(); }
  // The page of the active pane; null once the window has no tabs.
  BrowserPage* activePage() const;
  bool shows(luciole::TabId page) const;

  // Requests focus with a launch's token once the first frame is shown.
  void activateWhenPresented(std::string token) { m_pendingActivationToken = std::move(token); }
  // Builds the chooser's footer for `page`, its only tab.
  void attachChooser(BrowserPage& page);
  // The settings changed.
  void settingsChanged();
  // With browser.show_folder_in_title, names the window after its active pane's tab label; otherwise "Luciole".
  // FileChooser windows keep the title their request asked for.
  void syncTitle();
  void dismissTooltip();

  // The surface stopped running. The window stays until nothing uses its surface any more; call releasePages() once
  // its tabs left the workspace.
  void setClosed();
  bool closed() const { return m_closed; }
  void releasePages();
  // Takes one page out of the window, before it moves to another.
  void releasePage(luciole::TabId page);
  // The application exits: detaches the pages and drops the scene.
  void destroyScene();

  // The window gained or lost keyboard focus.
  void focusChanged(bool entered);
  // Input that no popup and no chooser control took.
  void keyboard(const KeyboardEvent& event);
  void pointer(const PointerEvent& event);
  // Where files dragged from another application land. `pins` are the folders dragged from a sidebar, if any.
  luciole::FileDropTarget externalDrop(float x, float y, const std::vector<luciole::Bookmark>* pins);
  // Where files dragged from page `source` land outside of it: a tab or the other pane.
  std::optional<std::pair<luciole::Location, LayoutRect>> foreignDrop(luciole::TabId source, float x, float y) const;

private:
  void prepare(bool layoutNeeded = true);
  void buildScene();
  // Shows the toolbar and sidebar of `page`, the active one.
  void takeChrome(luciole::TabId page);
  void releaseChrome();
  void mount(const std::vector<luciole::TabId>& pages, luciole::TabId active);
  void layout(const luciole::TabWindow& window, const luciole::TabLayout& tab, BrowserPage& active);
  void syncTooltip();
  void syncVisibility();
  bool pageDragging() const;
  // The mounted page under a point, `fallback` over the chrome around the panes.
  luciole::TabId pageAt(float x, float y, luciole::TabId fallback) const;
  // The dispatcher's focus moved: the pages hear it and the pane that holds it becomes the active one.
  void inputFocusChanged(InputArea* focused);
  // Next, previous and numbered tab keys; true when `event` was one.
  bool tabKey(const KeyboardEvent& event, const luciole::TabPane& pane);
  // Tracks the pointer on the resize border of a window Luciole decorates; a left press there resizes the window.
  // True when it consumed the event.
  bool resizeBorderPointer(const PointerEvent& event, BrowserPage& active);
  // The mouse's Back and Forward buttons act on the pane under the pointer.
  void navigateHistory(bool back, float x, float y);

  luciole::WindowId m_id;
  WaylandConnection& m_connection;
  RenderContext& m_renderer;
  AnimationManager& m_animations;
  TextInputService& m_input;
  BrowserWindowHost& m_host;
  TabCommands& m_commands;
  luciole::TabWorkspace& m_model;
  const luciole::BrowserSettings& m_settings;
  luciole::WindowSurface m_surface;
  std::string m_pendingActivationToken;
  std::unique_ptr<Node> m_root;
  // The root paints the one window background behind every area, so no seam or corner shows through.
  Flex* m_background = nullptr;
  double m_backgroundOpacity = -1.0;
  Node* m_toolbar = nullptr;
  Box* m_activePaneBar = nullptr;
  Box* m_dialogBackdrop = nullptr;
  // The window's only scene input: tab strip, chrome and every mounted page share it.
  InputDispatcher m_dispatcher;
  TabStrip m_tabs;
  PaneDividers m_dividers;
  // Page that took the last pointer event outside the tab strip, 0 for the strip; a held button stays with it.
  luciole::TabId m_pointerPage = 0;
  TooltipPresenter* m_tooltip = nullptr;
  // The title last sent to the compositor; browser windows start as "Luciole".
  std::string m_title = "Luciole";
  std::vector<luciole::TabId> m_mounted;
  // The page whose toolbar and sidebar the window shows.
  luciole::TabId m_chromeOwner = 0;
  // The xdg_toplevel resize edges under the pointer while it rests on the window's resize border, 0 elsewhere.
  std::uint32_t m_resizeEdges = 0;
  bool m_closed = false;
  bool m_visibleOnOutput = true;
  float m_pointerX = 0, m_pointerY = 0;
  // The chooser's footer waits in `m_pendingFooter` until the scene root exists. The session is the last member: it
  // goes before the scene its footer pointers point into.
  Node* m_chooserFooter = nullptr;
  std::unique_ptr<Node> m_pendingFooter;
  std::unique_ptr<FileChooserSession> m_chooser;
};
