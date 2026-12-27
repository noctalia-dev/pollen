#pragma once

#include "app/window_move_gesture.h"
#include "app/workspace_command.h"
#include "browser/tab_workspace.h"
#include "core/timer_manager.h"
#include "fs/location.h"
#include "render/scene/node.h"

#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace luciole {
  struct BrowserSettings;
  class WindowSurface;
} // namespace luciole
class Box;
class Button;
class Flex;
class InputDispatcher;
class Label;
class Renderer;
class ScrollView;
struct PointerEvent;

// What the tab strips of every window ask of the application, which owns the pages.
class TabStripHost {
public:
  virtual void selectTab(luciole::WindowId window, luciole::TabId tab) = 0;
  // Runs `command` for `tab` on the next main loop iteration, as it may destroy the strip.
  virtual void deferTab(
      luciole::WindowId window, luciole::TabId tab, WorkspaceCommand command,
      std::optional<luciole::Location> location = std::nullopt
  ) = 0;
  virtual void showTabMenu(luciole::WindowId window, luciole::TabId tab, float x, float y) = 0;
  virtual std::string tabTitle(luciole::TabId tab) const = 0;
  // The folder a file dropped on the tab goes to.
  virtual std::optional<luciole::Location> tabLocation(luciole::TabId tab) const = 0;
  // Where the pane showing `page` leaves room for its tabs.
  virtual LayoutRect paneTabBounds(luciole::TabId page) const = 0;

protected:
  ~TabStripHost() = default;
};

// One window's tab bars and title bar buttons: a bar in the strip, or one above each pane. Owns their gestures:
// reordering and detaching a dragged tab, scrolling near the ends, and moving the window by the empty strip.
class TabStrip {
public:
  TabStrip(
      TabStripHost& host, luciole::TabWorkspace& model, const luciole::BrowserSettings& settings,
      luciole::WindowId window, luciole::WindowSurface& surface, InputDispatcher& dispatcher
  );
  TabStrip(const TabStrip&) = delete;
  TabStrip& operator=(const TabStrip&) = delete;

  // Adds the dragged tab's copy and its drop marker to the window's scene.
  void build(Node& root);
  // A FileChooser window keeps its one tab hidden.
  void hideTabs() { m_showTabs = false; }
  // Rebuilds the controls on the next rebuild() even if no label changed.
  void refresh() { m_refresh = true; }
  // `overlay`: a full-page overlay covers the panes. `holdsPointer`: a captured pointer belongs to the strip.
  void rebuild(const luciole::TabWindow& window, bool overlay, bool holdsPointer);
  // `filesDragged`: the tab under the pointer shows as the drop target.
  void layout(Renderer& renderer, const luciole::TabWindow& window, bool filesDragged);
  bool visible() const { return m_visible; }
  // True while pane `index` shows its own bar.
  bool paneBar(std::size_t index) const { return m_paneTabs && m_bars[index].scroll != nullptr; }
  void setSplit(bool split);

  // The pointer's position on the window, for every event before it is routed.
  void setPointer(float x, float y);
  bool contains(float x, float y) const;
  // A press the strip already holds: a pending window move, or a tab being dragged. True when consumed.
  bool gesturePointer(const PointerEvent& event);
  // An event over the strip.
  void pointer(const PointerEvent& event, float x, float y);
  bool tabPressed() const { return m_pressedTab.has_value(); }
  bool gestureActive() const { return m_move.pending() || m_pressedTab; }
  // Escape: ends the active gesture without its effect. False when there is none.
  bool cancelGesture();
  // Cancels pending dwell delay or active edge-hover scroll.
  void cancelHoverScroll();
  // The folder and bounds of the tab under a dragged file; `source` is the page it comes from.
  std::optional<std::pair<luciole::Location, LayoutRect>>
  destination(float x, float y, luciole::TabId source = 0) const;

private:
  struct TabBar {
    ScrollView* scroll = nullptr;
    Button* newTabButton = nullptr;
    std::vector<std::pair<luciole::TabId, Button*>> buttons;
    std::map<luciole::TabId, Button*> closeButtons;
    luciole::TabId selected = 0;
    // The selected tab while the other pane has focus.
    luciole::TabId unfocused = 0;
    float revealedWidth = 0;
    std::vector<std::pair<luciole::TabId, std::string>> labels;
  };

  // A pending move from an empty tab strip press; true when it consumed the event.
  bool movePointer(const PointerEvent& event);
  // Motion and release of a press held on a tab: reorders it, or detaches it into a new window. True when handled.
  bool dragPointer(const PointerEvent& event, float x, float y);
  const TabBar* barAt(float x, float y) const;
  const TabBar* dragBar() const;
  // The position a dropped tab takes among the target pane's tabs.
  static std::size_t dropIndex(const TabBar& bar, luciole::TabId tab, float x);
  // True when a tab dropped at `y` opens in a new window rather than moving within the strip.
  bool detaches(float y) const;
  // How far the tab bar scrolls per step while a dragged tab or hovered pointer is held near its ends; 0 elsewhere.
  float edgeScrollSpeed() const;
  // Starts or stops scrolling the tab bar for the dragged tab's or the resting pointer's position.
  void updateEdgeScroll();
  // Starts the dwell timer for edge-hover scrolling.
  void updateHoverScroll();
  // Shows the dragged tab's copy under the pointer and, while it would reorder, the marker where it lands.
  void layoutDrag(Renderer& renderer) const;
  void rebuildBar(TabBar& bar, const luciole::TabPane& pane, bool holdsPointer);

  TabStripHost& m_host;
  luciole::TabWorkspace& m_model;
  const luciole::BrowserSettings& m_settings;
  luciole::WindowId m_window;
  luciole::WindowSurface& m_surface;
  InputDispatcher& m_dispatcher;
  Node* m_root = nullptr;
  Flex* m_strip = nullptr;
  std::array<TabBar, 2> m_bars;
  Flex* m_actions = nullptr;
  Button* m_splitButton = nullptr;
  bool m_showTabs = true;
  bool m_refresh = true;
  bool m_visible = true;
  bool m_paneTabs = false;
  bool m_decorated = false;
  std::optional<luciole::TabId> m_pressedTab;
  bool m_dragging = false;
  float m_pointerX = 0, m_pointerY = 0;
  float m_pressX = 0, m_pressY = 0;
  // Where the press landed inside the pressed tab, so its dragged copy keeps that point under the pointer.
  float m_grabX = 0, m_grabY = 0;
  // A dragged tab's copy that follows the pointer, and the marker where it will land.
  Flex* m_ghost = nullptr;
  Label* m_ghostLabel = nullptr;
  Box* m_dropMarker = nullptr;
  // Scrolls the tab bar while a dragged tab or hovered pointer is held near either end of it.
  Timer m_edgeScroll;
  Timer m_hoverDelay;
  int m_hoverDirection = 0;
  // A left press on empty tab strip, until it becomes a window move.
  WindowMoveGesture m_move;
};
