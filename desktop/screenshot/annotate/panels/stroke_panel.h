#pragma once

#include "screenshot/annotate/tools.h"
#include "ui/controls/button.h"

#include <array>
#include <cstddef>
#include <functional>
#include <memory>

class Flex;
class Label;
class Renderer;
class Segmented;

namespace screenshot::annotate {

  // Stroke popover: the color swatches and the size controls of the current tool.
  class StrokePanel {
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

} // namespace screenshot::annotate
