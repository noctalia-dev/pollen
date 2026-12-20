#pragma once

#include <string_view>

class Box;
class Label;
class Node;
class Renderer;

namespace capture {

  // What the region overlay draws on each output around the selection: four dim strips framing the
  // undimmed hole, the selection outline just outside the hole, and the dimensions badge beside it.
  class RegionFrame {
  public:
    // Adds the strips (and, `withSelection`, the outline and badge) as children of `parent`.
    void build(Node& parent, float dimOpacity, float borderWidth, bool withSelection);
    [[nodiscard]] bool hasSelection() const noexcept { return m_selection != nullptr; }

    // Dims the whole surface and hides the outline and badge.
    void clear(float surfaceW, float surfaceH);
    // Cuts the hole (surface-local) and outlines it.
    void showHole(float surfaceW, float surfaceH, float x0, float y0, float x1, float y1);
    // Shows `text` in the badge, placed off the current hole.
    void showBadge(Renderer& renderer, std::string_view text, float surfaceW, float surfaceH);
    void hideBadge();

  private:
    void layoutStrips(float surfaceW, float surfaceH, float x0, float y0, float x1, float y1);

    Box* m_top = nullptr;
    Box* m_bottom = nullptr;
    Box* m_left = nullptr;
    Box* m_right = nullptr;
    Box* m_selection = nullptr;
    Box* m_badge = nullptr;
    Label* m_label = nullptr;
    float m_borderWidth = 0.0F;
    float m_holeX0 = 0.0F;
    float m_holeY0 = 0.0F;
    float m_holeX1 = 0.0F;
    float m_holeY1 = 0.0F;
  };

} // namespace capture
