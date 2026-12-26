#pragma once

#include "render/text/text_font.h"
#include "ui/palette.h"

#include <functional>
#include <string>

class DragDropController;
class InputArea;

namespace ui {

  class ControlEvents;

  // What the ui.* controls need from the surface their tree renders into. `events` and `dragDrop`
  // outlive the controls, so handlers may hold on to them; the rest is read on every render.
  struct ControlContext {
    ControlEvents& events;
    DragDropController& dragDrop;
    // Resolves a tree-supplied path (e.g. image source) to an absolute path.
    std::function<std::string(const std::string& path)> pathResolver;
    // Receives the input area of a freshly created control whose `focus` prop
    // is true. The host decides how (and whether) to grant keyboard focus.
    std::function<void(InputArea* area)> requestFocus;
    // Content scale for gaps, sizes and base radii. Controls apply interface rounding separately.
    float scale = 1.0F;
    // Additional multiplier applied only to text sizes.
    float fontScale = 1.0F;
    // Host text defaults for props the tree leaves unset, the font unscaled.
    TextFont defaultFont = {};
    ColorSpec defaultLabelColor = colorSpecFromRole(ColorRole::OnSurface);
    ColorSpec defaultGlyphColor = colorSpecFromRole(ColorRole::OnSurface);
    bool compactControls = false;

    [[nodiscard]] float scaled(double value) const { return static_cast<float>(value) * scale; }
    [[nodiscard]] std::string resolvePath(const std::string& path) const {
      return pathResolver ? pathResolver(path) : path;
    }
  };

} // namespace ui
