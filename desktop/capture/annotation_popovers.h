#pragma once

#include "capture/annotation_tools.h"
#include "ui/controls/button.h"
#include "ui/palette.h"

#include <array>
#include <cstddef>
#include <functional>
#include <memory>

class Flex;
class Label;
class Node;
class Renderer;
class Segmented;

namespace capture {

  // Panels and the toolbar keep this far from the output edges.
  inline constexpr float kAnnotationPanelEdgeMargin = 4.0F;

  // Translucent surface fill shared by the toolbar and its panels.
  ColorSpec annotationPanelFill();

  // A swatch-colored button face, shared by the stroke panel swatches and the toolbar's stroke button.
  Button::ButtonPalette annotationSwatchPalette(const AnnotationColor& color);

  // Shows or hides a node together with its layout slot. Returns true when that changed, so the
  // caller knows to re-lay its row.
  bool showAnnotationNode(Node* node, bool visible);

  // Places `panel` with its left edge at `x`, toward whichever side of the toolbar has more room,
  // clamped onto the output.
  void placeAnnotationPanel(Flex& panel, const Flex& toolbar, float x, float surfaceWidth, float surfaceHeight);

  // Stroke popover: the color swatches and the size controls of the current tool.
  class AnnotationStrokePanel {
  public:
    struct Actions {
      std::function<void(AnnotationColor)> setColor;
      std::function<void(std::size_t)> applySizePreset;
      std::function<void(double)> adjustWidth;
    };

    [[nodiscard]] std::unique_ptr<Flex> build(Actions actions);
    void refresh(const AnnotationToolState& tools, bool open, Renderer* renderer);
    void position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight);

  private:
    Flex* m_panel = nullptr;
    Flex* m_swatchRow = nullptr;
    std::array<Button*, kAnnotationSwatches.size()> m_swatches{};
    Segmented* m_sizePresets = nullptr;
    Label* m_sizeLabel = nullptr;
    // -2 = swatches not yet marked, -1 = no swatch matches the tool color.
    int m_markedSwatch = -2;
    bool m_syncingSizePreset = false;
  };

  // Zoom popover: the stepper and fit button for the display-only view transform.
  class AnnotationZoomPanel {
  public:
    struct Actions {
      std::function<void()> zoomOut;
      std::function<void()> zoomIn;
      std::function<void()> reset;
    };

    [[nodiscard]] std::unique_ptr<Flex> build(Actions actions);
    void refresh(double zoom, bool open, Renderer* renderer);
    void position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight);

  private:
    Flex* m_panel = nullptr;
    Label* m_label = nullptr;
  };

  // Capture popover: the actions that discard the edit and capture something new.
  class AnnotationCapturePanel {
  public:
    struct Actions {
      std::function<void()> captureRegion;
      std::function<void()> captureWindow;
    };

    [[nodiscard]] std::unique_ptr<Flex> build(Actions actions);
    void refresh(bool open, Renderer* renderer);
    void position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight);

  private:
    Flex* m_panel = nullptr;
  };

} // namespace capture
