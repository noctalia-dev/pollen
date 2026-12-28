#pragma once

#include "browser/tab_workspace.h"
#include "render/scene/node.h"

#include <array>
#include <optional>

namespace luciole {
  class WindowSurface;
}
class Box;
class BrowserPage;
class BrowserWindowHost;
class InputArea;
class Renderer;
struct PointerEvent;

// The draggable lines of one window: between the two panes of a split view, and along the docked preview's left edge.
// Owns their drags and divides the window's content area among the panes and the preview.
class PaneDividers {
public:
  struct Areas {
    // The second is only meaningful in a split view.
    std::array<LayoutRect, 2> panes;
    std::optional<LayoutRect> preview;
  };

  PaneDividers(
      BrowserWindowHost& host, luciole::TabWorkspace& model, luciole::WindowId window, luciole::WindowSurface& surface
  )
      : m_host(host), m_model(model), m_window(window), m_surface(surface) {}
  PaneDividers(const PaneDividers&) = delete;
  PaneDividers& operator=(const PaneDividers&) = delete;

  // Adds the lines to the window's scene.
  void build(Node& root);
  // Divides `body`, the area below the toolbar and beside the sidebar, and places the lines in it. `active` is the
  // page whose preview is docked.
  Areas layout(Renderer& renderer, const BrowserPage& active, const luciole::TabLayout& tab, LayoutRect body);
  // A full-page overlay covers the panes.
  void hide();

  bool dragging() const { return m_splitStart || m_previewWidth; }
  // Starts a drag when `event` is a left press on a line; true when it was.
  bool press(const PointerEvent& event, BrowserPage& active);
  // Every event while dragging().
  void drag(const PointerEvent& event, BrowserPage& active);
  // Escape: puts the dragged line back. False when none is dragged.
  bool cancel();
  // The window changed size: the preview's drag ends without its effect.
  void cancelPreview() { m_previewWidth.reset(); }

private:
  InputArea* addLine(Node& root, const char* focusKey, Box*& line);

  BrowserWindowHost& m_host;
  luciole::TabWorkspace& m_model;
  luciole::WindowId m_window;
  luciole::WindowSurface& m_surface;
  InputArea* m_split = nullptr;
  Box* m_splitLine = nullptr;
  InputArea* m_preview = nullptr;
  Box* m_previewLine = nullptr;
  // The split's fraction before its drag, while it is dragged.
  std::optional<float> m_splitStart;
  // The preview's width while its edge is dragged; saved on release.
  std::optional<int> m_previewWidth;
  // The panes' area, which the split's fraction refers to.
  LayoutRect m_panes{};
};
