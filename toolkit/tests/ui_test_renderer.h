#pragma once

#include "core/files/resource_paths.h"
#include "render/core/renderer.h"
#include "render/text/cairo_glyph_renderer.h"
#include "render/text/cairo_text_renderer.h"

#include <cstddef>
#include <cstdlib>
#include <string_view>
#include <vector>

class UiTestRenderer final : public Renderer {
public:
  UiTestRenderer() {
    m_text.initialize(nullptr, nullptr);
    m_glyph.initialize(paths::libraryAssetPath("fonts/pollen-tabler.ttf").string(), nullptr, nullptr);
  }

  TextMetrics measureText(
      std::string_view text, float fontSize, const TextFont& font, float maxWidth, int maxLines, TextAlign align,
      TextEllipsize ellipsize, bool useMarkup
  ) override {
    const auto m = m_text.measure(1.0F, text, fontSize, font, maxWidth, maxLines, align, ellipsize, useMarkup);
    return TextMetrics{
        .width = m.width,
        .left = m.left,
        .right = m.right,
        .top = m.top,
        .bottom = m.bottom,
        .lineCount = m.lineCount,
        .alignOffsetX = m.alignOffsetX
    };
  }

  TextMetrics measureFont(float fontSize, const TextFont& font) override {
    const auto m = m_text.measureFont(1.0F, fontSize, font);
    return TextMetrics{.top = m.top, .bottom = m.bottom};
  }

  void measureTextCursorStops(
      std::string_view text, float fontSize, const std::vector<std::size_t>& byteOffsets, std::vector<float>& outStops,
      const TextFont& font
  ) override {
    m_text.measureCursorStops(1.0F, text, fontSize, byteOffsets, outStops, font);
  }

  void measureTextCursorStopsWrapped(
      std::string_view text, float fontSize, const std::vector<std::size_t>& byteOffsets, float maxWidth,
      std::vector<TextCursorStop>& outStops, const TextFont& font
  ) override {
    m_text.measureCursorStopsWrapped(1.0F, text, fontSize, byteOffsets, maxWidth, outStops, font);
  }

  void measureTextCharSpans(
      std::string_view text, float fontSize, const std::vector<std::size_t>& byteOffsets,
      std::vector<TextCharSpan>& outSpans, const TextFont& font
  ) override {
    m_text.measureCharSpans(1.0F, text, fontSize, byteOffsets, outSpans, font);
  }

  TextMetrics measureGlyph(char32_t codepoint, float fontSize) override {
    const auto metrics = m_glyph.measureGlyph(1.0F, codepoint, fontSize);
    return {
        .width = metrics.width,
        .left = metrics.left,
        .right = metrics.right,
        .top = metrics.top,
        .bottom = metrics.bottom
    };
  }
  TextureManager& textureManager() override { std::abort(); }
  float renderScale() const noexcept override { return 1.0F; }

private:
  CairoTextRenderer m_text;
  CairoGlyphRenderer m_glyph;
};
