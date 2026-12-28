#include "core/files/resource_paths.h"
#include "render/core/render_math.h"
#include "render/text/cairo_text_renderer.h"
#include "render/text/font_registry.h"
#include "tests/test_check.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fontconfig/fontconfig.h>
#include <numeric>
#include <string>
#include <string_view>
#include <vector>
#include <wayland-util.h>

namespace {

  bool sameMetrics(const TextMetrics& lhs, const TextMetrics& rhs) {
    constexpr float epsilon = 0.0001F;
    return std::abs(lhs.width - rhs.width) < epsilon
        && std::abs(lhs.top - rhs.top) < epsilon
        && std::abs(lhs.bottom - rhs.bottom) < epsilon
        && lhs.lineCount == rhs.lineCount;
  }

  // Wrapping-boundary cache correctness: a cached measurement at one width must
  // not reuse metrics computed for a different width.
  void wrappingBoundaryCase(CairoTextRenderer& renderer) {
    const auto uncached = [](std::string_view text, const TextFont& font, float maxWidth) {
      CairoTextRenderer fresh;
      fresh.initialize(nullptr, nullptr);
      return fresh.measure({}, text, font, maxWidth, 3);
    };
    constexpr std::string_view text =
        "Error: Error while parsing table header: expected a comment or whitespace, saw 't'";
    const TextFont font;
    const float naturalWidth = renderer.measure({}, text, font).width;
    constexpr std::array deltas{0.0005F, 0.001F, 0.002F, 0.003F, 0.004F, 0.006F};

    bool boundaryFound = false;
    for (const float delta : deltas) {
      const auto above = uncached(text, font, naturalWidth + delta);
      const auto expectedBelow = uncached(text, font, naturalWidth - delta);
      if (above.lineCount == expectedBelow.lineCount) {
        continue;
      }

      [[maybe_unused]] const auto cachedAbove = renderer.measure({}, text, font, naturalWidth + delta, 3);
      const auto cachedBelow = renderer.measure({}, text, font, naturalWidth - delta, 3);
      // The cached measurement below the boundary must not reuse metrics from above it.
      TEST_CHECK(cachedBelow.lineCount == expectedBelow.lineCount);
      boundaryFound = true;
      break;
    }

    TEST_CHECK(boundaryFound);
  }

  // The metrics cache is keyed by content scale: interleaving 1.0x and 1.25x
  // measurements of the same text must return per-scale-repeatable results, and
  // an intervening call at the other scale must not corrupt the cached result.
  void scaleKeyedCacheCase(CairoTextRenderer& renderer) {
    constexpr std::string_view text = "The quick brown fox";
    const TextFont font{.size = 16.0F};

    const auto oneA = renderer.measure({}, text, font);
    const auto hiA = renderer.measure({1.25F}, text, font);
    const auto oneB = renderer.measure({}, text, font);     // cache hit at 1.0x
    const auto hiB = renderer.measure({1.25F}, text, font); // cache hit at 1.25x

    TEST_CHECK(sameMetrics(oneA, oneB));
    TEST_CHECK(sameMetrics(hiA, hiB));
  }

  // A slanted face must reach shaping and must not share cache entries with the upright one.
  void italicCase(CairoTextRenderer& renderer) {
    const TextFont font{.size = 40.0F};
    const float upright = renderer.measure({}, "lll", font).inkLeft;
    TEST_CHECK(renderer.measure({}, "lll", {.size = 40.0F, .italic = true}).inkLeft < upright);
    TEST_CHECK(renderer.measure({}, "lll", font).inkLeft == upright);
  }

  // The surface's text scale multiplies the font size.
  void textScaleCase(CairoTextRenderer& renderer) {
    constexpr std::string_view text = "The quick brown fox";
    TEST_CHECK(sameMetrics(
        renderer.measure({.text = 2.0F}, text, {.size = 10.0F}), renderer.measure({}, text, {.size = 20.0F})
    ));
  }

  void cursorStopsCase(CairoTextRenderer& renderer) {
    // At zero wrap width both paths use the same layout. The wrapped path always
    // queries Pango's strong caret, including inside ligatures and RTL runs.
    const auto check = [&](std::string_view text, const std::vector<std::size_t>& offsets, const TextFont& font = {}) {
      std::vector<float> stops;
      std::vector<TextCursorStop> reference;
      renderer.measureCursorStops({1.25F}, text, font, offsets, stops);
      renderer.measureCursorStopsWrapped({1.25F}, text, font, offsets, 0.0F, reference);
      TEST_CHECK(stops.size() == offsets.size());
      for (std::size_t i = 0; i < stops.size(); ++i) {
        TEST_NEAR(stops[i], reference[i].x, 0.01F);
      }
    };
    check("office", {0, 1, 2, 3, 4, 5, 6});
    // Noto Sans places carets inside its ffi ligature at unequal intervals.
    check("office", {0, 1, 2, 3, 4, 5, 6}, {.family = "Noto Sans"});
    check("officer fi", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, {.family = "Noto Sans"});
    check("a€b", {0, 1, 4, 5});
    check("a\tb", {0, 1, 2, 3});
    check("e\u0301x", {0, 1, 3, 4});
    check("aאב", {0, 1, 3, 5});
    check("a\nb", {0, 1, 2, 3});
    check("abc", {2, 0, 1, 3});

    const std::string pasted(80000, 'a');
    std::vector<std::size_t> offsets(pasted.size() + 1);
    std::ranges::iota(offsets, 0U);
    std::vector<float> stops;
    renderer.measureCursorStops({}, pasted, {}, offsets, stops);
    TEST_CHECK(stops.size() == offsets.size());
    TEST_CHECK(std::abs(stops.back() - renderer.measure({}, pasted).width) < 0.1F);
  }

  void middleEllipsisSpacingCase(CairoTextRenderer& renderer, const TextFont& font) {
    for (const float scale : {1.0F, 1.25F, 1.5F, 2.0F}) {
      const auto retained = renderer.measure({scale}, "MMM…MMM", font);
      const auto glyph = renderer.measure({scale}, "M", font);
      const float budget = retained.width + glyph.width * 0.5F;
      const auto text = std::string(40, 'M');
      const auto compact = renderer.measure({scale}, text, font, budget, 1, TextAlign::Start, TextEllipsize::Middle);
      TEST_NEAR(compact.width, retained.width, 0.01F);
      TEST_CHECK(compact.lineCount == 1);
      TEST_CHECK(sameMetrics(
          compact, renderer.measure({scale}, text, font, budget, 1, TextAlign::Start, TextEllipsize::Middle)
      ));
      for (const auto mode : {TextEllipsize::Start, TextEllipsize::End}) {
        const auto normal = renderer.measure({scale}, text, font, budget, 1, TextAlign::Start, mode);
        TEST_CHECK(std::abs(normal.width - budget) < 0.01F);
      }
      const auto spaces = renderer.measure({scale}, "MMM MMM", font);
      const auto unchanged =
          renderer.measure({scale}, "MMM MMM", font, spaces.width + 20.0F, 1, TextAlign::Start, TextEllipsize::Middle);
      TEST_CHECK(sameMetrics(spaces, unchanged));
    }
  }

  // Ceiled buffer extents paired with uniform renderScale projection keep
  // fixed logical positions on identical buffer pixels across resize steps.
  void fractionalScaleResizeStabilityCase() {
    constexpr std::uint32_t kDenom = 120U;
    constexpr std::array<std::uint32_t, 4> kNumerators{140U, 150U, 160U, 180U};
    constexpr float kFixedY = 24.3F;

    for (const std::uint32_t num : kNumerators) {
      const float scale = static_cast<float>(num) / static_cast<float>(kDenom);
      const double exactScale = static_cast<double>(num) / static_cast<double>(kDenom);
      float expectedBufferY = -1.0F;
      for (std::uint32_t logicalH = 500U; logicalH <= 520U; ++logicalH) {
        const auto bh = static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(logicalH) * static_cast<std::uint64_t>(num) + (kDenom - 1U)) / kDenom
        );
        TEST_CHECK(static_cast<double>(bh) >= static_cast<double>(logicalH) * exactScale);
        const wl_fixed_t srcH = wl_fixed_from_double(static_cast<double>(logicalH) * exactScale);
        TEST_CHECK(srcH <= wl_fixed_from_int(static_cast<int>(bh)));

        const float projH = static_cast<float>(bh) / scale;
        const float snappedLogicalY = snapToBufferPixel(kFixedY, scale);
        const float bufferY = (snappedLogicalY / projH) * static_cast<float>(bh);
        if (expectedBufferY < 0.0F) {
          expectedBufferY = bufferY;
        } else {
          TEST_CHECK(std::abs(bufferY - expectedBufferY) < 0.001F);
        }
      }
    }
  }

  void fontFamiliesCase(CairoTextRenderer& renderer) {
    constexpr float size = 20.F;
    const auto width = [&](const std::string& family) {
      return renderer.measure({}, "iiiiWWWW", {.size = size, .family = family}).width;
    };
    const auto code = [&] {
      return renderer.measure({}, "<tt>iiiiWWWW</tt>", {.size = size}, 0, 0, TextAlign::Start, TextEllipsize::End, true)
          .width;
    };
    const auto original = width("monospace");
    const auto originalCode = code();
    renderer.setFontFamilies({.regular = "serif", .monospace = "sans-serif"});
    TEST_NEAR(width(""), width("serif"), 0.1F);
    TEST_NEAR(width("monospace"), width("sans-serif"), 0.1F);
    TEST_NEAR(code() - width("sans-serif"), 2 * 0.3F * size, 1.F);
    renderer.setFontFamilies({});
    TEST_NEAR(width("monospace"), original, 0.1F);
    TEST_NEAR(code(), originalCode, 0.1F);
    renderer.setFontFamilies(
        {.monospace = text::resolveFontFamily("Missing Pollen Test Font", text::FontRole::Monospace)}
    );
    TEST_NEAR(width("monospace"), original, 0.1F);
    TEST_NEAR(code(), originalCode, 0.1F);
    renderer.setFontFamilies({});
  }

  // Inline code reserves its padding in the layout: wider than the same text in the monospace font, by both pads.
  void inlineCodePaddingCase(CairoTextRenderer& renderer) {
    constexpr float fontSize = 20.0F;
    const float code =
        renderer.measure({}, "<tt>x</tt>", {.size = fontSize}, 0.0F, 0, TextAlign::Start, TextEllipsize::End, true)
            .width;
    const float mono = renderer.measure({}, "x", {.size = fontSize, .family = "monospace"}).width;
    TEST_NEAR(code - mono, 2 * 0.3F * fontSize, 1.0F);
    // Wrapped code keeps measuring: the layout stays valid with several runs on several lines.
    const auto wrapped = renderer.measure(
        {}, "a <tt>one</tt> b <tt>two three four</tt>", {.size = fontSize}, 80.0F, 0, TextAlign::Start,
        TextEllipsize::End, true
    );
    TEST_CHECK(wrapped.lineCount > 1);
  }

  // Desktop font settings give sizes in points unless they say px, and may leave out either part.
  void fontNameCase() {
    const auto check = [](const std::string& name, std::string_view family, float pixels) {
      const auto font = text::parseFontName(name);
      TEST_CHECK(font.family == family);
      TEST_NEAR(font.pixels, pixels, 0.01F);
    };
    check("Noto Sans Bold 12", "Noto Sans", 16.0F);
    check("Noto Sans 14px", "Noto Sans", 14.0F);
    check("Noto Sans", "Noto Sans", 0.0F);
    check("", "", 0.0F);
    check(text::fontName("Noto Sans", 15), "Noto Sans", 15.0F);
  }

  // A font registered while running replaces the fallback in the family list and in every cached measurement.
  void registeredFontCase(CairoTextRenderer& renderer) {
    const std::string family = "noctalia-tabler-icons";
    const TextFont font{.size = 40.0F, .family = family};
    const std::string icon = "\uea01";
    TEST_CHECK(!std::ranges::contains(text::installedFontFamilies(), family));
    const auto fontBefore = renderer.measureFont({}, font);
    const auto textBefore = renderer.measure({}, icon, font);

    TEST_CHECK(text::registerFontFile(paths::libraryAssetPath("fonts/pollen-tabler.ttf")) == family);
    TEST_CHECK(std::ranges::contains(text::installedFontFamilies(), family));
    TEST_CHECK(!sameMetrics(renderer.measureFont({}, font), fontBefore));
    TEST_CHECK(!sameMetrics(renderer.measure({}, icon, font), textBefore));
  }
} // namespace

int main() {
  // Frees the registered font once the thread's font map is gone; leak checkers cannot see through fontconfig.
  std::atexit(FcFini);
  CairoTextRenderer renderer;
  renderer.initialize(nullptr, nullptr);

  scaleKeyedCacheCase(renderer);
  italicCase(renderer);
  textScaleCase(renderer);
  wrappingBoundaryCase(renderer);
  cursorStopsCase(renderer);
  middleEllipsisSpacingCase(renderer, {.family = "monospace"});
  middleEllipsisSpacingCase(renderer, {.family = "Noto Sans"});
  inlineCodePaddingCase(renderer);
  fontFamiliesCase(renderer);
  registeredFontCase(renderer);
  fontNameCase();
  fractionalScaleResizeStabilityCase();
  return 0;
}
