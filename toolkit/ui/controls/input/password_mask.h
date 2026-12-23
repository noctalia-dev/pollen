#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct Color;
class GlyphNode;
class Node;
class Renderer;

// The glyphs that stand in for a concealed text, one per character in equally wide cells. They are
// children of the node that shows the text.
class PasswordMask {
public:
  enum class Variant : std::uint8_t {
    CircleFilled = 0,
    RandomIcons = 1,
  };

  explicit PasswordMask(Node& parent) : m_parent(parent) {}

  // For every mask; a visible one follows at its next layout.
  static void setVariant(Variant variant) noexcept;
  [[nodiscard]] static float cellWidth(float fontSize);

  // Shows `count` glyphs from `x` on. A glyph that was not there before animates in.
  void layout(Renderer& renderer, std::size_t count, float fontSize, float x, float height);
  void clear() { resize(0); }
  void setColor(const Color& color);

private:
  void resize(std::size_t count);
  void animateIn(GlyphNode& glyph);

  Node& m_parent;
  std::vector<GlyphNode*> m_glyphs;
};
