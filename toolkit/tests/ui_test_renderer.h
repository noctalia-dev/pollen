#pragma once

#include "core/files/resource_paths.h"
#include "render/core/renderer.h"
#include "render/text/cairo_glyph_renderer.h"
#include "render/text/cairo_text_renderer.h"

#include <cstddef>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <vector>

class UiTestRenderer : public Renderer {
public:
  explicit UiTestRenderer(float textScale = 1.0F) : m_scale{.text = textScale} {
    m_text.initialize(nullptr, nullptr);
    m_glyph.initialize(paths::libraryAssetPath("fonts/pollen-tabler.ttf").string(), nullptr, nullptr);
  }

  TextMetrics measureText(
      std::string_view text, const TextFont& font, float maxWidth, int maxLines, TextAlign align,
      TextEllipsize ellipsize, bool useMarkup
  ) override {
    return m_text.measure(m_scale, text, font, maxWidth, maxLines, align, ellipsize, useMarkup);
  }

  TextMetrics measureFont(const TextFont& font) override { return m_text.measureFont(m_scale, font); }

  void measureTextCursorStops(
      std::string_view text, const TextFont& font, const std::vector<std::size_t>& byteOffsets,
      std::vector<float>& outStops
  ) override {
    m_text.measureCursorStops(m_scale, text, font, byteOffsets, outStops);
  }

  void measureTextCursorStopsWrapped(
      std::string_view text, const TextFont& font, const std::vector<std::size_t>& byteOffsets, float maxWidth,
      std::vector<TextCursorStop>& outStops
  ) override {
    m_text.measureCursorStopsWrapped(m_scale, text, font, byteOffsets, maxWidth, outStops);
  }

  std::unique_ptr<TextSelectionLayout> makeTextSelectionLayout(
      std::string_view text, const TextFont& font, float maxWidth, int maxLines, TextAlign align,
      TextEllipsize ellipsize, bool markup
  ) override {
    return m_text.makeTextSelectionLayout(m_scale, text, font, maxWidth, maxLines, align, ellipsize, markup);
  }

  void measureTextCharSpans(
      std::string_view text, const TextFont& font, const std::vector<std::size_t>& byteOffsets,
      std::vector<TextCharSpan>& outSpans
  ) override {
    m_text.measureCharSpans(m_scale, text, font, byteOffsets, outSpans);
  }

  TextMetrics measureGlyph(char32_t codepoint, float fontSize) override {
    return m_glyph.measureGlyph(1.0F, codepoint, fontSize);
  }
  TextureManager& textureManager() override { std::abort(); }
  float renderScale() const noexcept override { return 1.0F; }

private:
  TextRasterScale m_scale;
  CairoTextRenderer m_text;
  CairoGlyphRenderer m_glyph;
};
