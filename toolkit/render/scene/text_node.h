#pragma once

#include "render/core/color.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"

#include <string>
#include <type_traits>
#include <utility>

class TextNode : public Node {
public:
  TextNode() : Node(NodeType::Text) {}

  const std::string& text() const noexcept { return m_text; }
  const Color& color() const noexcept { return m_color; }
  float maxWidth() const noexcept { return m_maxWidth; }
  int maxLines() const noexcept { return m_maxLines; }
  const TextFont& font() const noexcept { return m_font; }

  void setText(std::string text) {
    if (m_text == text) {
      return;
    }
    m_text = std::move(text);
    markLayoutDirty();
  }

  void setFont(TextFont font) {
    if (m_font == font) {
      return;
    }
    m_font = std::move(font);
    markLayoutDirty();
  }

  // Changes one attribute in place, e.g. setFont(&TextFont::size, 12.0F); returns whether it changed.
  template <typename T> bool setFont(T TextFont::* member, std::type_identity_t<T> value) {
    if (m_font.*member == value) {
      return false;
    }
    m_font.*member = std::move(value);
    markLayoutDirty();
    return true;
  }

  void setColor(const Color& color) {
    if (m_color == color) {
      return;
    }
    m_color = color;
    markPaintDirty();
  }

  void setMaxWidth(float maxWidth) {
    if (m_maxWidth == maxWidth) {
      return;
    }
    m_maxWidth = maxWidth;
    markLayoutDirty();
  }

  void setMaxLines(int maxLines) {
    if (m_maxLines == maxLines) {
      return;
    }
    m_maxLines = maxLines;
    markLayoutDirty();
  }

  TextAlign textAlign() const noexcept { return m_textAlign; }

  void setTextAlign(TextAlign align) {
    if (m_textAlign == align) {
      return;
    }
    m_textAlign = align;
    markLayoutDirty();
  }

  TextEllipsize ellipsize() const noexcept { return m_ellipsize; }

  void setEllipsize(TextEllipsize ellipsize) {
    if (m_ellipsize == ellipsize) {
      return;
    }
    m_ellipsize = ellipsize;
    markLayoutDirty();
  }

  bool useMarkup() const noexcept { return m_useMarkup; }

  void setUseMarkup(bool markup) {
    if (m_useMarkup == markup) {
      return;
    }
    m_useMarkup = markup;
    markLayoutDirty();
  }

  bool hasShadow() const noexcept { return m_hasShadow; }
  const Color& shadowColor() const noexcept { return m_shadowColor; }
  float shadowOffsetX() const noexcept { return m_shadowOffsetX; }
  float shadowOffsetY() const noexcept { return m_shadowOffsetY; }

  void setShadow(const Color& color, float offsetX, float offsetY) {
    m_hasShadow = true;
    m_shadowColor = color;
    m_shadowOffsetX = offsetX;
    m_shadowOffsetY = offsetY;
    markPaintDirty();
  }

  void clearShadow() {
    if (!m_hasShadow) {
      return;
    }
    m_hasShadow = false;
    markPaintDirty();
  }

private:
  std::string m_text;
  TextFont m_font;
  float m_maxWidth = 0.0F;
  int m_maxLines = 0;
  Color m_color;
  TextAlign m_textAlign = TextAlign::Start;
  TextEllipsize m_ellipsize = TextEllipsize::End;
  bool m_useMarkup = false;
  bool m_hasShadow = false;
  Color m_shadowColor;
  float m_shadowOffsetX = 0.0F;
  float m_shadowOffsetY = 0.0F;
};
